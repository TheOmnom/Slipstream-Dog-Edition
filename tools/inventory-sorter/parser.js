(function (global) {
  'use strict';

  const NS = (global.SlipstreamSorter = global.SlipstreamSorter || {});

  const ROOT_ID = '__ROOT__';
  const TRASH_VIRTUAL_ID = '__TRASH__';

  /**
   * Parse Slipstream Inventory Tree Export text faithfully to inventory_organizer.cpp:
   *   # Slipstream Inventory Tree Export — Scope: <scope>
   *   F <uuid> | <path> [SYSTEM]
   *   I <uuid> | <type> | <path>
   *
   * Uses a DFS ancestor stack so folders or items containing " / " inside their own
   * display names (e.g. "Cheval D'or / TWI WW / K9 Vest [HUD]") attach to their exact
   * real parent without creating phantom intermediate folders.
   */
  function parseSlipstreamExport(text) {
    if (!text || typeof text !== 'string') {
      throw new Error('Input text is empty.');
    }

    const lines = text.split(/\r?\n/);
    let scope = 'My Inventory';

    const folders = new Map();
    const items = new Map();

    // Create virtual root folder representing "My Inventory"
    folders.set(ROOT_ID, {
      id: ROOT_ID,
      uuid: null,
      name: 'My Inventory',
      parentId: null,
      origParentId: null,
      origRawPath: '',
      isSystem: true,
      isRoot: true,
      isNew: false,
      isProtected: false,
      trashed: false,
      childFolderIds: [],
      childItemIds: [],
      hasSlashInName: false,
    });

    // Stack of active folders in DFS pre-order: { id, rawPath }
    const stack = [];
    // Track normalized original paths to detect duplicates for safe MOVE emission
    const origPathCounts = new Map();
    let parsedFolders = 0;
    let parsedItems = 0;

    for (let i = 0; i < lines.length; i++) {
      const raw = lines[i];
      if (!raw) continue;

      if (raw.charCodeAt(0) === 35 /* '#' */) {
        const mScope = raw.match(/Scope:\s*(.+?)\s*$/i);
        if (mScope) scope = mScope[1];
        continue;
      }

      if (raw.startsWith('F ')) {
        const sep = raw.indexOf(' | ', 2);
        if (sep === -1) continue;
        const uuid = raw.slice(2, sep).trim();
        let pathPart = raw.slice(sep + 3).trim();
        let isSystem = false;
        if (pathPart.endsWith(' [SYSTEM]')) {
          isSystem = true;
          pathPart = pathPart.slice(0, -9).trimEnd();
        }
        if (!uuid || !pathPart) continue;

        // Pop DFS stack until top is an exact path prefix ("<top> / ") of pathPart
        while (stack.length > 0) {
          const top = stack[stack.length - 1];
          if (
            pathPart.length > top.rawPath.length + 3 &&
            pathPart.startsWith(top.rawPath) &&
            pathPart.slice(top.rawPath.length, top.rawPath.length + 3) === ' / '
          ) {
            break;
          }
          stack.pop();
        }

        const parentId = stack.length > 0 ? stack[stack.length - 1].id : ROOT_ID;
        const parentRawPath = stack.length > 0 ? stack[stack.length - 1].rawPath : '';
        const name = parentRawPath ? pathPart.slice(parentRawPath.length + 3) : pathPart;

        // Deduplicate UUID if somehow exported twice
        if (folders.has(uuid)) continue;

        const folderNode = {
          id: uuid,
          uuid,
          name,
          parentId,
          origParentId: parentId,
          origRawPath: pathPart,
          isSystem,
          isRoot: false,
          isNew: false,
          isProtected: false,
          trashed: false,
          childFolderIds: [],
          childItemIds: [],
          hasSlashInName: name.includes('/') || name.includes('\\'),
        };

        folders.set(uuid, folderNode);
        folders.get(parentId).childFolderIds.push(uuid);
        stack.push({ id: uuid, rawPath: pathPart });
        parsedFolders++;

        const normOrig = normalizeSlipstreamPath(pathPart);
        origPathCounts.set(normOrig, (origPathCounts.get(normOrig) || 0) + 1);
      } else if (raw.startsWith('I ')) {
        const sep1 = raw.indexOf(' | ', 2);
        if (sep1 === -1) continue;
        const sep2 = raw.indexOf(' | ', sep1 + 3);
        if (sep2 === -1) continue;

        const uuid = raw.slice(2, sep1).trim();
        const assetType = raw.slice(sep1 + 3, sep2).trim();
        const pathPart = raw.slice(sep2 + 3).trim();
        if (!uuid || !pathPart) continue;

        // Match against deepest active folder on stack whose rawPath + " / " prefixes pathPart
        let parentId = ROOT_ID;
        let name = pathPart;
        for (let s = stack.length - 1; s >= 0; s--) {
          const cand = stack[s];
          if (
            pathPart.length > cand.rawPath.length + 3 &&
            pathPart.startsWith(cand.rawPath) &&
            pathPart.slice(cand.rawPath.length, cand.rawPath.length + 3) === ' / '
          ) {
            parentId = cand.id;
            name = pathPart.slice(cand.rawPath.length + 3);
            break;
          }
        }

        if (items.has(uuid)) continue;

        const itemNode = {
          id: uuid,
          uuid,
          name,
          assetType: assetType || 'Object',
          parentId,
          origParentId: parentId,
          origRawPath: pathPart,
          trashed: false,
        };

        items.set(uuid, itemNode);
        folders.get(parentId).childItemIds.push(uuid);
        parsedItems++;
      }
    }

    if (parsedFolders === 0 && parsedItems === 0) {
      throw new Error(
        'No valid Slipstream lines found. Expected lines starting with "F <uuid> | <path>" or "I <uuid> | <type> | <path>".'
      );
    }

    // Collect distinct asset types for filter dropdown
    const assetTypeSet = new Set();
    for (const it of items.values()) assetTypeSet.add(it.assetType);

    return {
      scope,
      rootId: ROOT_ID,
      trashVirtualId: TRASH_VIRTUAL_ID,
      folders,
      items,
      origPathCounts,
      assetTypes: Array.from(assetTypeSet).sort((a, b) => a.localeCompare(b)),
      stats: {
        initialFolders: parsedFolders,
        initialItems: parsedItems,
      },
    };
  }

  /**
   * Matches Slipstream's splitPathSegments + joinSegmentsNorm normalization.
   */
  function normalizeSlipstreamPath(pathStr) {
    if (!pathStr) return '';
    const cleaned = pathStr.replace(/▸/g, '/').replace(/\\/g, '/');
    const segs = cleaned
      .split('/')
      .map((s) => s.trim())
      .filter(Boolean);
    if (segs.length > 0 && segs[0].toLowerCase() === 'my inventory') {
      segs.shift();
    }
    return segs.map((s) => s.toLowerCase()).join('/');
  }

  /**
   * Compute display path ("A / B / C") from root for any folder id in current live state.
   */
  function getFolderPathSegments(state, folderId) {
    const segs = [];
    let cur = folderId;
    let guard = 0;
    while (cur && cur !== ROOT_ID && guard++ < 128) {
      const f = state.folders.get(cur);
      if (!f) break;
      segs.push(f.name);
      cur = f.parentId;
    }
    segs.reverse();
    return segs;
  }

  function getFolderDisplayPath(state, folderId) {
    if (!folderId || folderId === ROOT_ID) return 'My Inventory';
    const segs = getFolderPathSegments(state, folderId);
    return segs.length ? segs.join(' / ') : 'My Inventory';
  }

  function isAncestorOrEqual(state, ancestorId, nodeFolderId) {
    if (ancestorId === nodeFolderId) return true;
    let cur = nodeFolderId;
    let guard = 0;
    while (cur && guard++ < 128) {
      const f = state.folders.get(cur);
      if (!f) return false;
      if (f.parentId === ancestorId) return true;
      cur = f.parentId;
    }
    return false;
  }

  /**
   * Compute recursive folder/item counts (excluding trashed nodes) in a single bottom-up pass.
   */
  function computeFolderCounts(state) {
    const counts = new Map();
    function visit(fid) {
      const f = state.folders.get(fid);
      if (!f || f.trashed) return { folders: 0, items: 0 };
      let totalF = 0;
      let totalI = 0;
      for (const cid of f.childItemIds) {
        const it = state.items.get(cid);
        if (it && !it.trashed) totalI++;
      }
      for (const subId of f.childFolderIds) {
        const sub = state.folders.get(subId);
        if (!sub || sub.trashed) continue;
        totalF++;
        const subC = visit(subId);
        totalF += subC.folders;
        totalI += subC.items;
      }
      const res = { folders: totalF, items: totalI };
      counts.set(fid, res);
      return res;
    }
    visit(ROOT_ID);
    return counts;
  }

  NS.ROOT_ID = ROOT_ID;
  NS.TRASH_VIRTUAL_ID = TRASH_VIRTUAL_ID;
  NS.parseSlipstreamExport = parseSlipstreamExport;
  NS.normalizeSlipstreamPath = normalizeSlipstreamPath;
  NS.getFolderPathSegments = getFolderPathSegments;
  NS.getFolderDisplayPath = getFolderDisplayPath;
  NS.isAncestorOrEqual = isAncestorOrEqual;
  NS.computeFolderCounts = computeFolderCounts;
})(window);
