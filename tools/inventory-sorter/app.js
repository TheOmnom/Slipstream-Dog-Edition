(function (global) {
  'use strict';

  const NS = global.SlipstreamSorter;
  const ROOT_ID = NS.ROOT_ID;

  // ---------------------------------------------------------------------------
  // Application State
  // ---------------------------------------------------------------------------
  const app = {
    inv: null, // Parsed inventory object from parser.js
    rawExportText: '', // Preserved for lightweight session save/load
    folderCounts: new Map(), // folderId -> { folders, items }
    expanded: new Set([ROOT_ID]),
    currentFolderId: ROOT_ID,
    selectedKeys: new Set(), // Keys are "F:<id>" or "I:<id>"
    lastClickedIndex: -1,
    sortField: 'name', // 'name' | 'type' | 'path'
    sortAsc: true,

    // Visible flattened arrays for virtual scrolling
    treeVisible: [], // [{ id, depth, hasChildren, isExpanded }]
    listVisible: [], // [{ key, kind: 'F'|'I', id, name, type, parentId, origPath, isModified, isNew, isSystem, isProtected }]

    // History (Undo/Redo)
    undoStack: [],
    redoStack: [],

    // UX Helpers
    newFolderSeq: 1,
    pinnedDestIds: [], // Sticky destination folders (shown at top of right-click menu & Quick Move)
    recentDestIds: [],
    appliedBatches: new Set(), // Batch indices marked applied in exporter
    activeBatchIndex: 1,
    lastCompiled: null,
    dragPayload: null, // { keys: ["F:...", "I:..."] }

    // Modal state
    newFolderParentId: ROOT_ID,
    moveTargetKeys: [],
    moveHighlightIdx: 0,
    moveFlatOptions: [],
  };

  // DOM Cache
  const $ = (id) => document.getElementById(id);

  // ---------------------------------------------------------------------------
  // Helpers & Utilities
  // ---------------------------------------------------------------------------
  let toastTimer = null;
  function showToast(msg) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.remove('hidden');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.add('hidden'), 2600);
  }

  function escapeHtml(str) {
    return String(str)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function folderHasProtectedAncestor(folderId) {
    let cur = folderId;
    let guard = 0;
    while (cur && cur !== ROOT_ID && guard++ < 128) {
      const f = app.inv.folders.get(cur);
      if (!f) break;
      if (f.isProtected) return true;
      cur = f.parentId;
    }
    return false;
  }

  function isEntryProtected(kind, id) {
    if (!app.inv) return false;
    if (kind === 'F') {
      const f = app.inv.folders.get(id);
      if (!f) return false;
      return f.isSystem || f.isProtected || folderHasProtectedAncestor(f.parentId);
    }
    const it = app.inv.items.get(id);
    if (!it) return false;
    return folderHasProtectedAncestor(it.parentId);
  }

  function addRecentDest(folderId) {
    if (!folderId) return;
    app.recentDestIds = [folderId, ...app.recentDestIds.filter((x) => x !== folderId)].slice(0, 8);
    renderQuickTargets();
  }

  function isPinnedDest(folderId) {
    return app.pinnedDestIds.includes(folderId);
  }

  function getLivePinnedDestIds() {
    if (!app.inv) return [];
    return app.pinnedDestIds.filter((id) => {
      const f = app.inv.folders.get(id);
      return f && !f.trashed;
    });
  }

  function togglePinnedDest(folderId) {
    if (!app.inv) return;
    const f = app.inv.folders.get(folderId);
    if (!f || f.trashed) return;
    const idx = app.pinnedDestIds.indexOf(folderId);
    if (idx !== -1) {
      app.pinnedDestIds.splice(idx, 1);
      refreshAllUI();
      showToast(`Unpinned "${f.name}" from Pinned Folders`);
    } else {
      app.pinnedDestIds.push(folderId);
      refreshAllUI();
      showToast(`📌 Pinned "${f.name}" — right-click any item/folder to move here`);
    }
  }

  function getPinnedFolderShortLabel(folderId, liveIds) {
    const f = app.inv.folders.get(folderId);
    if (!f) return '';
    // If multiple pinned folders share the same name, show parent for clarity
    let dupCount = 0;
    const low = f.name.toLowerCase();
    for (const pid of liveIds) {
      const pf = app.inv.folders.get(pid);
      if (pf && pf.name.toLowerCase() === low) dupCount++;
    }
    if (dupCount > 1 && f.parentId && f.parentId !== ROOT_ID) {
      const parent = app.inv.folders.get(f.parentId);
      if (parent) return `${parent.name} / ${f.name}`;
    }
    return f.name;
  }

  /**
   * Builds the top "Pinned Folders" section for right-click menus so users can
   * 1-click move any item, notecard, folder, or multi-selection to any pinned folder.
   */
  function buildPinnedContextItems(targetKeys) {
    const livePinned = getLivePinnedDestIds();
    if (!livePinned.length || !targetKeys.length) return [];

    // Filter out destinations that are invalid for ALL targetKeys (e.g. moving a single folder into itself)
    const validPinned = livePinned.filter((destId) => {
      if (targetKeys.length === 1 && targetKeys[0].startsWith('F:')) {
        const srcFid = targetKeys[0].slice(2);
        if (NS.isAncestorOrEqual(app.inv, srcFid, destId)) return false;
      }
      return true;
    });
    if (!validPinned.length) return [];

    const countPrefix = targetKeys.length > 1 ? `Move ${targetKeys.length} to ` : 'Move to ';
    const out = [{ header: 'Pinned Folders' }];
    for (const destId of validPinned) {
      const labelName = getPinnedFolderShortLabel(destId, livePinned);
      const fullPath = NS.getFolderDisplayPath(app.inv, destId);
      const f = app.inv.folders.get(destId);
      const parentHint =
        f && f.parentId && f.parentId !== ROOT_ID && !labelName.includes(' / ')
          ? app.inv.folders.get(f.parentId)?.name || ''
          : '';
      out.push({
        label: `📌 ${countPrefix}${labelName}`,
        sub: parentHint,
        title: `Move to: ${fullPath}`,
        pinnedDest: true,
        onClick: () => doMoveEntries(targetKeys, destId),
      });
    }
    out.push({ sep: true });
    return out;
  }

  function formatNumber(n) {
    return Number(n || 0).toLocaleString();
  }

  // ---------------------------------------------------------------------------
  // Undoable Mutation Engine
  // ---------------------------------------------------------------------------
  function pushUndo(action) {
    app.undoStack.push(action);
    if (app.undoStack.length > 200) app.undoStack.shift();
    app.redoStack.length = 0;
    updateUndoButtons();
  }

  function updateUndoButtons() {
    $('btnUndo').disabled = app.undoStack.length === 0;
    $('btnRedo').disabled = app.redoStack.length === 0;
  }

  function removeFromArray(arr, val) {
    const idx = arr.indexOf(val);
    if (idx !== -1) arr.splice(idx, 1);
  }

  function setFolderParentLowLevel(folderId, newParentId) {
    const f = app.inv.folders.get(folderId);
    if (!f || f.parentId === newParentId) return;
    const oldP = app.inv.folders.get(f.parentId);
    if (oldP) removeFromArray(oldP.childFolderIds, folderId);
    f.parentId = newParentId;
    const newP = app.inv.folders.get(newParentId);
    if (newP && !newP.childFolderIds.includes(folderId)) {
      newP.childFolderIds.push(folderId);
    }
  }

  function setItemParentLowLevel(itemId, newParentId) {
    const it = app.inv.items.get(itemId);
    if (!it || it.parentId === newParentId) return;
    const oldP = app.inv.folders.get(it.parentId);
    if (oldP) removeFromArray(oldP.childItemIds, itemId);
    it.parentId = newParentId;
    const newP = app.inv.folders.get(newParentId);
    if (newP && !newP.childItemIds.includes(itemId)) {
      newP.childItemIds.push(itemId);
    }
  }

  /**
   * Create a nested chain of folders under parentId (e.g. "Winter Wolf / 07 - Extras").
   * Reuses any existing non-trashed subfolder matching case-insensitively.
   * Returns { finalId, createdNodes[] }.
   */
  function ensureNestedFolder(parentId, rawPath) {
    const cleaned = String(rawPath || '').replace(/\\/g, '/').trim();
    const segs = cleaned
      .split('/')
      .map((s) => s.trim())
      .filter(Boolean);
    if (segs.length === 0) {
      throw new Error('Folder name cannot be empty.');
    }
    for (const s of segs) {
      if (s === '.' || s === '..') throw new Error('Invalid folder segment name.');
    }

    let curParent = parentId || ROOT_ID;
    const createdNodes = [];

    for (const seg of segs) {
      const pNode = app.inv.folders.get(curParent);
      if (!pNode) throw new Error('Parent folder no longer exists.');

      // Look for existing non-trashed direct child with same name (case-insensitive)
      let matchId = null;
      const segLow = seg.toLowerCase();
      for (const cid of pNode.childFolderIds) {
        const cf = app.inv.folders.get(cid);
        if (cf && !cf.trashed && cf.name.toLowerCase() === segLow) {
          matchId = cid;
          break;
        }
      }

      if (matchId) {
        curParent = matchId;
        app.expanded.add(matchId);
        continue;
      }

      const newId = `__NEW_${app.newFolderSeq++}__`;
      const node = {
        id: newId,
        uuid: null,
        name: seg,
        parentId: curParent,
        origParentId: null,
        origRawPath: '',
        isSystem: false,
        isRoot: false,
        isNew: true,
        isProtected: false,
        trashed: false,
        childFolderIds: [],
        childItemIds: [],
        hasSlashInName: false,
      };
      app.inv.folders.set(newId, node);
      pNode.childFolderIds.push(newId);
      app.expanded.add(curParent);
      app.expanded.add(newId);
      createdNodes.push(node);
      curParent = newId;
    }

    return { finalId: curParent, createdNodes };
  }

  function applyCommand(cmd, isUndo) {
    if (cmd.type === 'CREATE_FOLDERS') {
      if (isUndo) {
        for (let i = cmd.nodes.length - 1; i >= 0; i--) {
          const n = cmd.nodes[i];
          const p = app.inv.folders.get(n.parentId);
          if (p) removeFromArray(p.childFolderIds, n.id);
          app.inv.folders.delete(n.id);
          if (app.currentFolderId === n.id) app.currentFolderId = n.parentId || ROOT_ID;
        }
      } else {
        for (const n of cmd.nodes) {
          const clone = Object.assign({}, n, { childFolderIds: [], childItemIds: [] });
          app.inv.folders.set(clone.id, clone);
          const p = app.inv.folders.get(clone.parentId);
          if (p && !p.childFolderIds.includes(clone.id)) p.childFolderIds.push(clone.id);
          app.expanded.add(clone.parentId);
        }
      }
    } else if (cmd.type === 'MOVE') {
      if (isUndo) {
        for (const m of cmd.moves) {
          if (m.kind === 'F') setFolderParentLowLevel(m.id, m.oldParentId);
          else setItemParentLowLevel(m.id, m.oldParentId);
        }
        // If move also auto-created folders, remove them on undo
        if (cmd.createdNodes && cmd.createdNodes.length) {
          for (let i = cmd.createdNodes.length - 1; i >= 0; i--) {
            const n = cmd.createdNodes[i];
            const p = app.inv.folders.get(n.parentId);
            if (p) removeFromArray(p.childFolderIds, n.id);
            app.inv.folders.delete(n.id);
            if (app.currentFolderId === n.id) app.currentFolderId = n.parentId || ROOT_ID;
          }
        }
      } else {
        if (cmd.createdNodes && cmd.createdNodes.length) {
          for (const n of cmd.createdNodes) {
            if (!app.inv.folders.has(n.id)) {
              const clone = Object.assign({}, n, { childFolderIds: [], childItemIds: [] });
              app.inv.folders.set(clone.id, clone);
              const p = app.inv.folders.get(clone.parentId);
              if (p && !p.childFolderIds.includes(clone.id)) p.childFolderIds.push(clone.id);
              app.expanded.add(clone.parentId);
            }
          }
        }
        for (const m of cmd.moves) {
          if (m.kind === 'F') setFolderParentLowLevel(m.id, m.newParentId);
          else setItemParentLowLevel(m.id, m.newParentId);
        }
      }
    } else if (cmd.type === 'TRASH') {
      const targetTrashed = !isUndo;
      for (const t of cmd.entries) {
        if (t.kind === 'F') {
          const f = app.inv.folders.get(t.id);
          if (f) {
            f.trashed = targetTrashed;
            if (targetTrashed && NS.isAncestorOrEqual(app.inv, f.id, app.currentFolderId)) {
              app.currentFolderId = f.parentId || ROOT_ID;
            }
          }
        } else {
          const it = app.inv.items.get(t.id);
          if (it) it.trashed = targetTrashed;
        }
      }
    } else if (cmd.type === 'RESTORE_TRASH') {
      const targetTrashed = isUndo;
      for (const t of cmd.entries) {
        if (t.kind === 'F') {
          const f = app.inv.folders.get(t.id);
          if (f) f.trashed = targetTrashed;
        } else {
          const it = app.inv.items.get(t.id);
          if (it) it.trashed = targetTrashed;
        }
      }
    } else if (cmd.type === 'REVERT') {
      for (const r of cmd.reverts) {
        if (r.kind === 'F') {
          const f = app.inv.folders.get(r.id);
          if (f) {
            f.trashed = isUndo ? r.oldTrashed : false;
            setFolderParentLowLevel(r.id, isUndo ? r.oldParentId : r.origParentId);
          }
        } else {
          const it = app.inv.items.get(r.id);
          if (it) {
            it.trashed = isUndo ? r.oldTrashed : false;
            setItemParentLowLevel(r.id, isUndo ? r.oldParentId : r.origParentId);
          }
        }
      }
    }
  }

  function performUndo() {
    if (!app.undoStack.length) return;
    const cmd = app.undoStack.pop();
    applyCommand(cmd, true);
    app.redoStack.push(cmd);
    updateUndoButtons();
    refreshAllUI();
    showToast(`Undid: ${cmd.label}`);
  }

  function performRedo() {
    if (!app.redoStack.length) return;
    const cmd = app.redoStack.pop();
    applyCommand(cmd, false);
    app.undoStack.push(cmd);
    updateUndoButtons();
    refreshAllUI();
    showToast(`Redid: ${cmd.label}`);
  }

  // High-level operations
  function doMoveEntries(keys, destFolderId, extraCreatedNodes) {
    if (!app.inv || !keys.length) return;
    const destF = app.inv.folders.get(destFolderId);
    if (!destF || destF.trashed) {
      showToast('Invalid destination folder.');
      return;
    }

    const moves = [];
    let skippedSystem = 0;
    let skippedProtected = 0;
    let skippedCycle = 0;

    for (const key of keys) {
      const kind = key[0];
      const id = key.slice(2);
      if (kind === 'F') {
        const f = app.inv.folders.get(id);
        if (!f || f.isRoot || f.trashed) continue;
        if (f.isSystem) {
          skippedSystem++;
          continue;
        }
        if (f.isProtected || folderHasProtectedAncestor(f.parentId)) {
          skippedProtected++;
          continue;
        }
        if (NS.isAncestorOrEqual(app.inv, f.id, destFolderId)) {
          skippedCycle++;
          continue;
        }
        if (f.parentId === destFolderId) continue;
        moves.push({ kind: 'F', id: f.id, oldParentId: f.parentId, newParentId: destFolderId });
      } else if (kind === 'I') {
        const it = app.inv.items.get(id);
        if (!it || it.trashed) continue;
        if (folderHasProtectedAncestor(it.parentId)) {
          skippedProtected++;
          continue;
        }
        if (it.parentId === destFolderId) continue;
        moves.push({ kind: 'I', id: it.id, oldParentId: it.parentId, newParentId: destFolderId });
      }
    }

    if (moves.length === 0 && (!extraCreatedNodes || extraCreatedNodes.length === 0)) {
      if (skippedSystem) showToast('Skipped protected [SYSTEM] folder(s).');
      else if (skippedProtected) showToast('Skipped locked Do-Not-Touch folder/items.');
      else if (skippedCycle) showToast('Cannot move a folder into itself or its subfolder.');
      else showToast('Selected entries are already in that folder.');
      return;
    }

    for (const m of moves) {
      if (m.kind === 'F') setFolderParentLowLevel(m.id, m.newParentId);
      else setItemParentLowLevel(m.id, m.newParentId);
    }

    const destName = NS.getFolderDisplayPath(app.inv, destFolderId);
    pushUndo({
      type: 'MOVE',
      label: `Move ${moves.length} entr${moves.length === 1 ? 'y' : 'ies'} → ${destF.name}`,
      moves,
      createdNodes: extraCreatedNodes || [],
    });

    // Clear selection for moved items
    app.selectedKeys.clear();
    addRecentDest(destFolderId);
    refreshAllUI();

    let msg = `Moved ${moves.length} to "${destName}"`;
    if (skippedSystem || skippedProtected || skippedCycle) {
      msg += ` (skipped ${skippedSystem + skippedProtected + skippedCycle} protected/invalid)`;
    }
    showToast(msg);
  }

  function doTrashEntries(keys) {
    if (!app.inv || !keys.length) return;
    const entries = [];
    let skipped = 0;

    for (const key of keys) {
      const kind = key[0];
      const id = key.slice(2);
      if (kind === 'F') {
        const f = app.inv.folders.get(id);
        if (!f || f.isRoot || f.trashed) continue;
        if (f.isSystem || f.isProtected || folderHasProtectedAncestor(f.parentId)) {
          skipped++;
          continue;
        }
        entries.push({ kind: 'F', id: f.id });
      } else if (kind === 'I') {
        const it = app.inv.items.get(id);
        if (!it || it.trashed) continue;
        if (folderHasProtectedAncestor(it.parentId)) {
          skipped++;
          continue;
        }
        entries.push({ kind: 'I', id: it.id });
      }
    }

    if (!entries.length) {
      showToast(skipped ? 'Cannot trash protected [SYSTEM] or locked entries.' : 'Nothing to trash.');
      return;
    }

    const cmd = {
      type: 'TRASH',
      label: `Trash ${entries.length} entr${entries.length === 1 ? 'y' : 'ies'}`,
      entries,
    };
    applyCommand(cmd, false);
    pushUndo(cmd);
    app.selectedKeys.clear();
    refreshAllUI();
    showToast(`Staged ${entries.length} for TRASH${skipped ? ` (${skipped} protected skipped)` : ''}`);
  }

  function doRestoreTrash(entries) {
    if (!entries.length) return;
    const cmd = {
      type: 'RESTORE_TRASH',
      label: `Restore ${entries.length} from Trash`,
      entries,
    };
    applyCommand(cmd, false);
    pushUndo(cmd);
    refreshAllUI();
    renderTrashModal();
    showToast(`Restored ${entries.length} from Trash`);
  }

  function doRevertEntries(keys) {
    const reverts = [];
    for (const key of keys) {
      const kind = key[0];
      const id = key.slice(2);
      if (kind === 'F') {
        const f = app.inv.folders.get(id);
        if (!f || f.isRoot || f.isNew) continue;
        if (f.parentId !== f.origParentId || f.trashed) {
          reverts.push({ kind: 'F', id: f.id, oldParentId: f.parentId, origParentId: f.origParentId, oldTrashed: f.trashed });
        }
      } else {
        const it = app.inv.items.get(id);
        if (!it) continue;
        if (it.parentId !== it.origParentId || it.trashed) {
          reverts.push({ kind: 'I', id: it.id, oldParentId: it.parentId, origParentId: it.origParentId, oldTrashed: it.trashed });
        }
      }
    }
    if (!reverts.length) return;
    const cmd = { type: 'REVERT', label: `Revert ${reverts.length} change(s)`, reverts };
    applyCommand(cmd, false);
    pushUndo(cmd);
    app.selectedKeys.clear();
    refreshAllUI();
    showToast(`Reverted ${reverts.length} change(s)`);
  }

  // ---------------------------------------------------------------------------
  // Loading Export & Session Save/Resume
  // ---------------------------------------------------------------------------
  function loadExportText(text, sourceLabel) {
    const parsed = NS.parseSlipstreamExport(text);
    app.inv = parsed;
    app.rawExportText = text;
    app.expanded = new Set([ROOT_ID]);
    app.currentFolderId = ROOT_ID;
    app.selectedKeys.clear();
    app.undoStack = [];
    app.redoStack = [];
    app.newFolderSeq = 1;
    app.pinnedDestIds = [];
    app.recentDestIds = [];
    app.appliedBatches = new Set();
    app.activeBatchIndex = 1;

    // Populate asset type filter
    const selType = $('selTypeFilter');
    selType.innerHTML = '<option value="all">All Types</option>';
    for (const t of parsed.assetTypes) {
      const opt = document.createElement('option');
      opt.value = t;
      opt.textContent = t;
      selType.appendChild(opt);
    }

    // Show organizer UI
    $('welcomeScreen').classList.add('hidden');
    $('organizerLayout').classList.remove('hidden');
    $('btnSaveSession').disabled = false;
    $('btnViewTrash').disabled = false;
    $('btnExportScript').disabled = false;

    updateUndoButtons();
    refreshAllUI();
    showToast(
      `Loaded ${formatNumber(parsed.stats.initialFolders)} folders & ${formatNumber(parsed.stats.initialItems)} items${sourceLabel ? ` (${sourceLabel})` : ''}`
    );
  }

  function saveSessionToJson() {
    if (!app.inv) return;

    // Serialize only minimal delta + raw export text so file stays clean & exact
    const newFolders = [];
    const movedFolders = [];
    const trashedFolders = [];
    const protectedFolders = [];

    // Preserve DFS creation order for new folders
    function collectNew(fid) {
      const f = app.inv.folders.get(fid);
      if (!f) return;
      for (const cid of f.childFolderIds) {
        const cf = app.inv.folders.get(cid);
        if (!cf) continue;
        if (cf.isNew) {
          newFolders.push({ id: cf.id, name: cf.name, parentId: cf.parentId, trashed: cf.trashed, isProtected: cf.isProtected });
        }
        collectNew(cid);
      }
    }
    collectNew(ROOT_ID);

    for (const f of app.inv.folders.values()) {
      if (f.isRoot || f.isNew) continue;
      if (f.parentId !== f.origParentId) movedFolders.push([f.id, f.parentId]);
      if (f.trashed) trashedFolders.push(f.id);
      if (f.isProtected) protectedFolders.push(f.id);
    }

    const movedItems = [];
    const trashedItems = [];
    for (const it of app.inv.items.values()) {
      if (it.parentId !== it.origParentId) movedItems.push([it.id, it.parentId]);
      if (it.trashed) trashedItems.push(it.id);
    }

    const payload = {
      version: 1,
      savedAt: new Date().toISOString(),
      rawExportText: app.rawExportText,
      newFolderSeq: app.newFolderSeq,
      newFolders,
      movedFolders,
      trashedFolders,
      protectedFolders,
      movedItems,
      trashedItems,
      pinnedDestIds: app.pinnedDestIds,
      recentDestIds: app.recentDestIds,
      appliedBatches: Array.from(app.appliedBatches),
      batchSize: Number($('selBatchSize').value) || 200,
    };

    const blob = new Blob([JSON.stringify(payload)], { type: 'application/json' });
    triggerDownload(blob, `slipstream_sort_session_${new Date().toISOString().slice(0, 10)}.json`);
    showToast('Session saved! You can resume anytime.');
  }

  function loadSessionFromJson(jsonText) {
    const data = JSON.parse(jsonText);
    if (!data || !data.rawExportText) {
      throw new Error('Invalid session file: missing export data.');
    }
    loadExportText(data.rawExportText, 'resumed session');

    app.newFolderSeq = data.newFolderSeq || 1;
    // Recreate new folders first (multi-pass safe)
    const pendingNew = (data.newFolders || []).slice();
    let safety = 0;
    while (pendingNew.length && safety++ < 20) {
      for (let i = pendingNew.length - 1; i >= 0; i--) {
        const nf = pendingNew[i];
        if (app.inv.folders.has(nf.parentId)) {
          const node = {
            id: nf.id,
            uuid: null,
            name: nf.name,
            parentId: nf.parentId,
            origParentId: null,
            origRawPath: '',
            isSystem: false,
            isRoot: false,
            isNew: true,
            isProtected: !!nf.isProtected,
            trashed: !!nf.trashed,
            childFolderIds: [],
            childItemIds: [],
            hasSlashInName: false,
          };
          app.inv.folders.set(node.id, node);
          app.inv.folders.get(nf.parentId).childFolderIds.push(node.id);
          pendingNew.splice(i, 1);
        }
      }
    }

    for (const [fid, newPid] of data.movedFolders || []) {
      if (app.inv.folders.has(fid) && app.inv.folders.has(newPid)) {
        setFolderParentLowLevel(fid, newPid);
      }
    }
    for (const fid of data.trashedFolders || []) {
      const f = app.inv.folders.get(fid);
      if (f) f.trashed = true;
    }
    for (const fid of data.protectedFolders || []) {
      const f = app.inv.folders.get(fid);
      if (f) f.isProtected = true;
    }
    for (const [iid, newPid] of data.movedItems || []) {
      if (app.inv.items.has(iid) && app.inv.folders.has(newPid)) {
        setItemParentLowLevel(iid, newPid);
      }
    }
    for (const iid of data.trashedItems || []) {
      const it = app.inv.items.get(iid);
      if (it) it.trashed = true;
    }

    app.pinnedDestIds = (data.pinnedDestIds || []).filter((id) => app.inv.folders.has(id));
    app.recentDestIds = (data.recentDestIds || []).filter((id) => app.inv.folders.has(id));
    app.appliedBatches = new Set(data.appliedBatches || []);
    if (data.batchSize !== undefined) $('selBatchSize').value = String(data.batchSize);

    refreshAllUI();
    showToast('Session restored with all pending edits!');
  }

  function triggerDownload(blob, filename) {
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  }

  // ---------------------------------------------------------------------------
  // Computing Flattened Tree & List Data + Virtual Rendering
  // ---------------------------------------------------------------------------
  function refreshAllUI() {
    if (!app.inv) return;
    app.folderCounts = NS.computeFolderCounts(app.inv);
    rebuildTreeVisible();
    rebuildListVisible();
    renderBreadcrumbs();
    renderQuickTargets();
    updateTopBadges();
    updateSelectionButtons();
  }

  function updateTopBadges() {
    const compiled = NS.compileSlipstreamScript(app.inv, {
      batchSize: Number($('selBatchSize').value) || 200,
      includeComments: $('chkIncludeComments').checked,
      forceUuidDestinations: $('chkUuidDestinations').checked,
    });
    app.lastCompiled = compiled;

    const rootC = app.folderCounts.get(ROOT_ID) || { folders: 0, items: 0 };
    $('inventoryStats').textContent = `${formatNumber(rootC.folders)} folders · ${formatNumber(rootC.items)} items`;
    $('changesBadge').textContent = formatNumber(compiled.totals.all);

    const trashBadge = $('trashBadge');
    trashBadge.textContent = formatNumber(compiled.totals.trash);
    trashBadge.className = compiled.totals.trash > 0 ? 'badge badge-danger' : 'badge badge-muted';
  }

  function rebuildTreeVisible() {
    const query = $('treeSearchInput').value.trim().toLowerCase();
    const modifiedOnly = $('chkTreeModifiedOnly').checked;
    const rows = [];

    if (!query && !modifiedOnly) {
      // Standard expandable hierarchy DFS
      function walk(fid, depth) {
        const f = app.inv.folders.get(fid);
        if (!f || f.trashed) return;

        // Sort child folders alphabetically (system folders stay natural alpha too)
        const liveKids = [];
        for (const cid of f.childFolderIds) {
          const cf = app.inv.folders.get(cid);
          if (cf && !cf.trashed) liveKids.push(cf);
        }
        liveKids.sort((a, b) => a.name.localeCompare(b.name, undefined, { sensitivity: 'base' }));

        const hasChildren = liveKids.length > 0;
        const isExpanded = app.expanded.has(fid);
        rows.push({ id: fid, depth, hasChildren, isExpanded });

        if (hasChildren && isExpanded) {
          for (const kid of liveKids) {
            walk(kid.id, depth + 1);
          }
        }
      }
      walk(ROOT_ID, 0);
    } else {
      // Filtered mode: show matching folders + their ancestors so context stays clear
      const matched = new Set();
      const ancestors = new Set([ROOT_ID]);

      for (const f of app.inv.folders.values()) {
        if (f.isRoot || f.trashed) continue;
        const isMod = f.isNew || f.parentId !== f.origParentId;
        if (modifiedOnly && !isMod) continue;
        if (query) {
          const disp = NS.getFolderDisplayPath(app.inv, f.id).toLowerCase();
          if (!disp.includes(query)) continue;
        }
        matched.add(f.id);
        let cur = f.parentId;
        while (cur && !ancestors.has(cur)) {
          ancestors.add(cur);
          const pf = app.inv.folders.get(cur);
          cur = pf ? pf.parentId : null;
        }
      }

      function walkFiltered(fid, depth) {
        const f = app.inv.folders.get(fid);
        if (!f || f.trashed) return;
        if (fid !== ROOT_ID && !matched.has(fid) && !ancestors.has(fid)) return;

        const liveKids = [];
        for (const cid of f.childFolderIds) {
          const cf = app.inv.folders.get(cid);
          if (cf && !cf.trashed && (matched.has(cid) || ancestors.has(cid))) liveKids.push(cf);
        }
        liveKids.sort((a, b) => a.name.localeCompare(b.name, undefined, { sensitivity: 'base' }));
        rows.push({ id: fid, depth, hasChildren: liveKids.length > 0, isExpanded: true });
        for (const kid of liveKids) walkFiltered(kid.id, depth + 1);
      }
      walkFiltered(ROOT_ID, 0);
    }

    app.treeVisible = rows;
    $('treeStatus').textContent = `${formatNumber(Math.max(0, rows.length - 1))} visible folders`;
    renderTreeVirtual();
  }

  function renderTreeVirtual() {
    const vp = $('treeViewport');
    const rowH = 27;
    const total = app.treeVisible.length;
    $('treeSpacer').style.height = total * rowH + 'px';

    const scrollTop = vp.scrollTop;
    const viewH = vp.clientHeight || 600;
    const startIdx = Math.max(0, Math.floor(scrollTop / rowH) - 6);
    const endIdx = Math.min(total, Math.ceil((scrollTop + viewH) / rowH) + 6);

    const container = $('treeRows');
    container.style.transform = `translateY(${startIdx * rowH}px)`;

    const html = [];
    for (let i = startIdx; i < endIdx; i++) {
      const r = app.treeVisible[i];
      const f = app.inv.folders.get(r.id);
      if (!f) continue;

      const isActive = f.id === app.currentFolderId;
      const isMoved = !f.isRoot && !f.isNew && f.parentId !== f.origParentId;
      const counts = app.folderCounts.get(f.id) || { folders: 0, items: 0 };
      const padLeft = 6 + r.depth * 14;

      const chev = r.hasChildren ? (r.isExpanded ? '▾' : '▸') : '';
      const icon = f.isRoot ? '🏠' : f.isSystem ? '🔒' : f.isProtected ? '🛡️' : f.isNew ? '✨' : '📁';

      let badges = '';
      if (isPinnedDest(f.id)) badges += '<span class="tag tag-pinned" title="Pinned Move Destination">📌</span>';
      if (f.isNew) badges += '<span class="tag tag-new">NEW</span>';
      else if (isMoved) badges += '<span class="tag tag-moved">MOVED</span>';
      if (f.isProtected && !f.isRoot) badges += '<span class="tag tag-dnt">LOCK</span>';

      const totalCount = counts.folders + counts.items;
      const countStr = totalCount > 0 ? `<span class="tree-count">${formatNumber(totalCount)}</span>` : '';

      const draggable = !f.isRoot && !f.isSystem && !f.isProtected ? 'draggable="true"' : '';
      const cls = ['tree-row', isActive ? 'active' : '', f.isSystem || f.isProtected ? 'locked-row' : ''].filter(Boolean).join(' ');

      html.push(
        `<div class="${cls}" data-fid="${escapeHtml(f.id)}" style="padding-left:${padLeft}px" ${draggable} title="${escapeHtml(NS.getFolderDisplayPath(app.inv, f.id))}">` +
          `<span class="tree-chevron" data-toggle-fid="${escapeHtml(f.id)}">${chev}</span>` +
          `<span class="tree-icon">${icon}</span>` +
          `<span class="tree-label">${escapeHtml(f.name)}</span>` +
          `<span class="tree-badges">${badges}${countStr}</span>` +
        `</div>`
      );
    }
    container.innerHTML = html.join('');
  }

  function rebuildListVisible() {
    const rawSearch = $('listSearchInput').value.trim();
    const scope = $('selSearchScope').value; // 'folder' | 'subtree' | 'all'
    const kindFilter = $('selKindFilter').value; // 'all' | 'folders' | 'items' | 'modified'
    const typeFilter = $('selTypeFilter').value;
    const useRegex = $('chkRegexSearch').checked;
    const hideProtected = $('chkHideProtected').checked;

    $('btnClearSearch').classList.toggle('hidden', !rawSearch);

    // Build matcher
    let matcher = null;
    if (rawSearch) {
      if (useRegex) {
        try {
          const rx = new RegExp(rawSearch, 'i');
          matcher = (text) => rx.test(text);
        } catch (_e) {
          matcher = () => false;
        }
      } else {
        const low = rawSearch.toLowerCase();
        matcher = (text) => text.toLowerCase().includes(low);
      }
    }

    // Effective scope: if user types a search while scope='folder', still respect selected scope
    const targetFolderIds = [];
    if (scope === 'folder') {
      targetFolderIds.push(app.currentFolderId);
    } else if (scope === 'subtree') {
      function collectSub(fid) {
        const f = app.inv.folders.get(fid);
        if (!f || f.trashed) return;
        targetFolderIds.push(fid);
        for (const cid of f.childFolderIds) collectSub(cid);
      }
      collectSub(app.currentFolderId);
    } else {
      for (const f of app.inv.folders.values()) {
        if (!f.trashed) targetFolderIds.push(f.id);
      }
    }

    const rows = [];
    const wantFolders = kindFilter === 'all' || kindFilter === 'folders' || kindFilter === 'modified';
    const wantItems = kindFilter === 'all' || kindFilter === 'items' || kindFilter === 'modified';
    const onlyModified = kindFilter === 'modified';

    for (const fid of targetFolderIds) {
      const parentF = app.inv.folders.get(fid);
      if (!parentF || parentF.trashed) continue;
      if (hideProtected && (parentF.isProtected || folderHasProtectedAncestor(parentF.id))) continue;

      const parentPath = scope === 'folder' ? '' : NS.getFolderDisplayPath(app.inv, fid);

      if (wantFolders && (typeFilter === 'all' || typeFilter === 'Folder')) {
        for (const cid of parentF.childFolderIds) {
          const cf = app.inv.folders.get(cid);
          if (!cf || cf.trashed) continue;
          if (hideProtected && (cf.isProtected || cf.name.toLowerCase() === 'trash')) continue;

          const isMoved = !cf.isNew && cf.parentId !== cf.origParentId;
          const isModified = cf.isNew || isMoved;
          if (onlyModified && !isModified) continue;

          const fullSearchTarget = scope === 'folder' ? cf.name : `${parentPath} / ${cf.name}`;
          if (matcher && !matcher(fullSearchTarget)) continue;

          rows.push({
            key: 'F:' + cf.id,
            kind: 'F',
            id: cf.id,
            name: cf.name,
            type: 'Folder',
            parentId: cf.parentId,
            locText: scope === 'folder' ? (isMoved ? `from: ${cf.origRawPath}` : '') : parentPath,
            origPath: cf.origRawPath,
            isNew: cf.isNew,
            isMoved,
            isModified,
            isSystem: cf.isSystem,
            isProtected: cf.isProtected,
          });
        }
      }

      if (wantItems) {
        for (const iid of parentF.childItemIds) {
          const it = app.inv.items.get(iid);
          if (!it || it.trashed) continue;
          if (typeFilter !== 'all' && it.assetType !== typeFilter) continue;

          const isMoved = it.parentId !== it.origParentId;
          if (onlyModified && !isMoved) continue;

          const fullSearchTarget = scope === 'folder' ? it.name : `${parentPath} / ${it.name}`;
          if (matcher && !matcher(fullSearchTarget)) continue;

          rows.push({
            key: 'I:' + it.id,
            kind: 'I',
            id: it.id,
            name: it.name,
            type: it.assetType,
            parentId: it.parentId,
            locText: scope === 'folder' ? (isMoved ? `from: ${it.origRawPath}` : '') : parentPath,
            origPath: it.origRawPath,
            isNew: false,
            isMoved,
            isModified: isMoved,
            isSystem: false,
            isProtected: false,
          });
        }
      }
    }

    // Sort: folders always stay grouped above items when sorting by name, unless sorting by type/path
    const dir = app.sortAsc ? 1 : -1;
    rows.sort((a, b) => {
      if (app.sortField === 'name') {
        if (a.kind !== b.kind) return a.kind === 'F' ? -1 : 1;
        return dir * a.name.localeCompare(b.name, undefined, { sensitivity: 'base' });
      }
      if (app.sortField === 'type') {
        const tc = a.type.localeCompare(b.type);
        if (tc !== 0) return dir * tc;
        return a.name.localeCompare(b.name, undefined, { sensitivity: 'base' });
      }
      const pc = (a.locText || '').localeCompare(b.locText || '', undefined, { sensitivity: 'base' });
      if (pc !== 0) return dir * pc;
      return a.name.localeCompare(b.name, undefined, { sensitivity: 'base' });
    });

    app.listVisible = rows;
    $('listEmptyState').classList.toggle('hidden', rows.length > 0);
    $('listStatus').textContent = `${formatNumber(rows.length)} ${rows.length === 1 ? 'entry' : 'entries'}`;

    // Reset select-all checkbox state
    syncSelectAllCheckbox();
    renderListVirtual();
  }

  function renderListVirtual() {
    const vp = $('listViewport');
    const rowH = 30;
    const total = app.listVisible.length;
    $('listSpacer').style.height = total * rowH + 'px';

    const scrollTop = vp.scrollTop;
    const viewH = vp.clientHeight || 600;
    const startIdx = Math.max(0, Math.floor(scrollTop / rowH) - 6);
    const endIdx = Math.min(total, Math.ceil((scrollTop + viewH) / rowH) + 6);

    const container = $('listRows');
    container.style.transform = `translateY(${startIdx * rowH}px)`;

    const html = [];
    for (let i = startIdx; i < endIdx; i++) {
      const r = app.listVisible[i];
      const isSel = app.selectedKeys.has(r.key);
      const locked = isEntryProtected(r.kind, r.id);

      let icon = '📄';
      if (r.kind === 'F') {
        icon = r.isSystem ? '🔒' : r.isProtected ? '🛡️' : r.isNew ? '✨' : '📁';
      } else {
        const map = {
          Object: '📦',
          Clothing: '👕',
          'Body Part': '🧍',
          Animation: '🏃',
          Gesture: '💬',
          Sound: '🔊',
          Texture: '🖼️',
          Script: '📜',
          Notecard: '📝',
          Landmark: '📍',
          Material: '🎨',
          Settings: '🌅',
          'Calling Card': '🪪',
        };
        icon = map[r.type] || '📄';
      }

      let subCount = '';
      if (r.kind === 'F') {
        const c = app.folderCounts.get(r.id) || { folders: 0, items: 0 };
        subCount = `<span class="muted-text" style="margin-left:4px">(${formatNumber(c.folders)}f · ${formatNumber(c.items)}i)</span>`;
      }

      let tags = '';
      if (r.kind === 'F' && isPinnedDest(r.id)) tags += ' <span class="tag tag-pinned" title="Pinned Move Destination">📌</span>';
      if (r.isSystem) tags += ' <span class="tag tag-sys">SYSTEM</span>';
      if (r.isProtected) tags += ' <span class="tag tag-dnt">LOCK</span>';
      if (r.isNew) tags += ' <span class="tag tag-new">NEW</span>';
      else if (r.isMoved) tags += ' <span class="tag tag-moved">MOVED</span>';

      const draggable = !locked ? 'draggable="true"' : '';
      const cls = `list-row${isSel ? ' selected' : ''}`;

      html.push(
        `<div class="${cls}" data-idx="${i}" data-key="${escapeHtml(r.key)}" data-kind="${r.kind}" data-id="${escapeHtml(r.id)}" ${draggable}>` +
          `<div class="col-check"><input type="checkbox" class="row-chk" data-idx="${i}" ${isSel ? 'checked' : ''} /></div>` +
          `<div class="col-name row-name-cell" title="${escapeHtml(r.name)}">` +
            `<span>${icon}</span>` +
            `<span class="row-name-text ${r.kind === 'F' ? 'row-folder-name' : ''}">${escapeHtml(r.name)}</span>` +
            `${subCount}${tags}` +
          `</div>` +
          `<div class="col-type"><span class="type-pill type-${escapeHtml(r.type)}">${escapeHtml(r.type)}</span></div>` +
          `<div class="col-loc muted-text" title="${escapeHtml(r.locText)}">${escapeHtml(r.locText)}</div>` +
          `<div class="col-actions">` +
            (locked
              ? '<span class="muted-text">Locked</span>'
              : `<button class="row-action-btn" data-act="move" data-key="${escapeHtml(r.key)}" title="Move To...">➜</button>` +
                `<button class="row-action-btn" data-act="trash" data-key="${escapeHtml(r.key)}" title="Trash">🗑</button>`) +
          `</div>` +
        `</div>`
      );
    }
    container.innerHTML = html.join('');
  }

  function renderBreadcrumbs() {
    const bar = $('breadcrumbs');
    const chain = [];
    let cur = app.currentFolderId;
    let guard = 0;
    while (cur && guard++ < 128) {
      const f = app.inv.folders.get(cur);
      if (!f) break;
      chain.push(f);
      cur = f.parentId;
    }
    chain.reverse();

    bar.innerHTML = chain
      .map((f, idx) => {
        const isLast = idx === chain.length - 1;
        const btn = `<button class="crumb${isLast ? ' current' : ''}" data-crumb-fid="${escapeHtml(f.id)}">${escapeHtml(f.name)}</button>`;
        return isLast ? btn : btn + '<span class="crumb-sep">▸</span>';
      })
      .join('');
  }

  function renderQuickTargets() {
    const host = $('quickTargetsList');
    const livePinned = getLivePinnedDestIds();
    const pinnedSet = new Set(livePinned);
    const liveRecent = app.recentDestIds.filter((id) => {
      if (pinnedSet.has(id)) return false;
      const f = app.inv && app.inv.folders.get(id);
      return f && !f.trashed;
    });

    if (!livePinned.length && !liveRecent.length) {
      host.innerHTML = '<span class="muted-text">Right-click any folder → Pin as Destination</span>';
      return;
    }

    const parts = [];
    for (const id of livePinned) {
      const label = getPinnedFolderShortLabel(id, livePinned);
      const full = NS.getFolderDisplayPath(app.inv, id);
      parts.push(
        `<span class="quick-chip pinned-chip" data-quick-dest="${escapeHtml(id)}" title="Pinned destination — click to move selected to: ${escapeHtml(full)}">` +
          `📌 ${escapeHtml(label)}` +
          `<span class="chip-unpin" data-unpin-dest="${escapeHtml(id)}" title="Unpin destination">✕</span>` +
        `</span>`
      );
    }
    for (const id of liveRecent) {
      const f = app.inv.folders.get(id);
      const full = NS.getFolderDisplayPath(app.inv, id);
      parts.push(
        `<button class="quick-chip" data-quick-dest="${escapeHtml(id)}" title="Move selected items to: ${escapeHtml(full)}">📁 ${escapeHtml(f.name)}</button>`
      );
    }
    host.innerHTML = parts.join('');
  }

  function syncSelectAllCheckbox() {
    const chk = $('chkSelectAllVisible');
    if (!app.listVisible.length) {
      chk.checked = false;
      chk.indeterminate = false;
      return;
    }
    let selCount = 0;
    for (const r of app.listVisible) {
      if (app.selectedKeys.has(r.key)) selCount++;
    }
    chk.checked = selCount === app.listVisible.length;
    chk.indeterminate = selCount > 0 && selCount < app.listVisible.length;
  }

  function updateSelectionButtons() {
    const n = app.selectedKeys.size;
    $('btnMoveSelected').disabled = n === 0;
    $('btnTrashSelected').disabled = n === 0;

    // Show Revert button if any selected entry is modified
    let hasMod = false;
    for (const k of app.selectedKeys) {
      const kind = k[0];
      const id = k.slice(2);
      if (kind === 'F') {
        const f = app.inv.folders.get(id);
        if (f && !f.isNew && (f.parentId !== f.origParentId || f.trashed)) {
          hasMod = true;
          break;
        }
      } else {
        const it = app.inv.items.get(id);
        if (it && (it.parentId !== it.origParentId || it.trashed)) {
          hasMod = true;
          break;
        }
      }
    }
    $('btnRevertSelected').classList.toggle('hidden', !hasMod);

    const pill = $('selectionStatus');
    if (n > 0) {
      pill.textContent = `${formatNumber(n)} selected`;
      pill.classList.remove('hidden');
    } else {
      pill.classList.add('hidden');
    }
    syncSelectAllCheckbox();
  }

  function navigateToFolder(folderId) {
    if (!app.inv || !app.inv.folders.has(folderId)) return;
    app.currentFolderId = folderId;
    // Expand ancestors so folder is visible in left tree
    let cur = folderId;
    while (cur) {
      const f = app.inv.folders.get(cur);
      if (!f) break;
      if (f.parentId) app.expanded.add(f.parentId);
      cur = f.parentId;
    }
    app.selectedKeys.clear();
    app.lastClickedIndex = -1;
    $('listViewport').scrollTop = 0;
    rebuildTreeVisible();
    rebuildListVisible();
    renderBreadcrumbs();
    updateSelectionButtons();
  }

  // ---------------------------------------------------------------------------
  // Modals: Load, New Folder, Move To, Trash, Export Script
  // ---------------------------------------------------------------------------
  function openModal(id) {
    $(id).classList.remove('hidden');
  }
  function closeModal(id) {
    $(id).classList.add('hidden');
  }

  function openNewFolderModal(parentId) {
    app.newFolderParentId = parentId || app.currentFolderId || ROOT_ID;
    $('newFolderParentLabel').textContent = NS.getFolderDisplayPath(app.inv, app.newFolderParentId);
    $('inpNewFolderName').value = '';
    $('newFolderError').classList.add('hidden');
    openModal('modalNewFolder');
    setTimeout(() => $('inpNewFolderName').focus(), 20);
  }

  function confirmNewFolder() {
    const raw = $('inpNewFolderName').value.trim();
    const errEl = $('newFolderError');
    if (!raw) {
      errEl.textContent = 'Please enter a folder name.';
      errEl.classList.remove('hidden');
      return;
    }
    if (raw.includes('\\')) {
      errEl.textContent = 'Please use forward slash "/" for nested folders instead of backslash "\\".';
      errEl.classList.remove('hidden');
      return;
    }

    try {
      const { finalId, createdNodes } = ensureNestedFolder(app.newFolderParentId, raw);
      if (createdNodes.length > 0) {
        pushUndo({
          type: 'CREATE_FOLDERS',
          label: `Create "${raw}"`,
          nodes: createdNodes.map((n) => Object.assign({}, n)),
        });
      }
      closeModal('modalNewFolder');
      addRecentDest(finalId);
      refreshAllUI();
      showToast(
        createdNodes.length
          ? `Created folder: ${NS.getFolderDisplayPath(app.inv, finalId)}`
          : `Folder already exists: ${NS.getFolderDisplayPath(app.inv, finalId)}`
      );
    } catch (e) {
      errEl.textContent = e.message;
      errEl.classList.remove('hidden');
    }
  }

  function openMoveModal(keys) {
    if (!keys.length) return;
    app.moveTargetKeys = keys.slice();
    app.moveHighlightIdx = 0;
    $('moveModalTitle').textContent = `➜ Move ${keys.length} Selected ${keys.length === 1 ? 'Entry' : 'Entries'}`;
    $('inpMoveSearch').value = '';
    renderMovePickerResults();
    openModal('modalMoveTo');
    setTimeout(() => $('inpMoveSearch').focus(), 20);
  }

  function renderMovePickerResults() {
    const q = $('inpMoveSearch').value.trim();
    const qLow = q.toLowerCase();

    // Pinned & Recent destinations
    const recSec = $('moveRecentSection');
    const recList = $('moveRecentList');
    const livePinned = getLivePinnedDestIds();
    const pinnedSet = new Set(livePinned);
    const recIds = app.recentDestIds.filter((id) => {
      if (pinnedSet.has(id)) return false;
      const f = app.inv.folders.get(id);
      return f && !f.trashed;
    });
    if (!q && (livePinned.length || recIds.length)) {
      recSec.classList.remove('hidden');
      const secTitle = recSec.querySelector('.move-section-title');
      if (secTitle) {
        secTitle.textContent =
          livePinned.length && recIds.length
            ? 'Pinned & Recent Destinations'
            : livePinned.length
              ? 'Pinned Folders'
              : 'Recent Destinations';
      }
      const chips = [];
      for (const id of livePinned) {
        const disp = NS.getFolderDisplayPath(app.inv, id);
        chips.push(`<div class="dest-item" data-pick-dest="${escapeHtml(id)}"><span class="dest-path">📌 ${escapeHtml(disp)}</span><span class="tag tag-pinned">PINNED</span></div>`);
      }
      for (const id of recIds) {
        const disp = NS.getFolderDisplayPath(app.inv, id);
        chips.push(`<div class="dest-item" data-pick-dest="${escapeHtml(id)}"><span class="dest-path">⭐ ${escapeHtml(disp)}</span></div>`);
      }
      recList.innerHTML = chips.join('');
    } else {
      recSec.classList.add('hidden');
    }

    // Matching folders
    const matches = [];
    for (const f of app.inv.folders.values()) {
      if (f.trashed) continue;
      if (f.name.toLowerCase() === 'trash' && f.isSystem) continue;
      const disp = NS.getFolderDisplayPath(app.inv, f.id);
      if (!qLow || disp.toLowerCase().includes(qLow)) {
        matches.push({ id: f.id, disp, isNew: f.isNew });
      }
    }
    matches.sort((a, b) => {
      // Exact name or prefix match first
      if (qLow) {
        const aStarts = a.disp.toLowerCase().startsWith(qLow) ? 0 : 1;
        const bStarts = b.disp.toLowerCase().startsWith(qLow) ? 0 : 1;
        if (aStarts !== bStarts) return aStarts - bStarts;
      }
      return a.disp.localeCompare(b.disp, undefined, { sensitivity: 'base' });
    });

    const capped = matches.slice(0, 120);
    app.moveFlatOptions = capped;
    if (app.moveHighlightIdx >= capped.length) app.moveHighlightIdx = 0;

    // Show "Create & Move" button whenever query doesn't exactly match an existing folder path
    const exactExists = matches.some((m) => m.disp.toLowerCase() === qLow);
    const createHint = $('moveCreateHint');
    if (q && !exactExists && !q.includes('\\')) {
      createHint.classList.remove('hidden');
      $('btnMoveCreateAndGo').textContent = `✨ Create "${q}" & Move Here`;
    } else {
      createHint.classList.add('hidden');
    }

    $('moveResultsList').innerHTML = capped.length
      ? capped
          .map((m, idx) => {
            const hl = idx === app.moveHighlightIdx ? ' highlighted' : '';
            const badge = m.isNew ? '<span class="tag tag-new">NEW</span>' : '';
            return `<div class="dest-item${hl}" data-pick-dest="${escapeHtml(m.id)}"><span class="dest-path">📁 ${escapeHtml(m.disp)}</span>${badge}</div>`;
          })
          .join('')
      : '<div class="muted-text" style="padding:12px">No existing folder matches. Click "Create & Move Here" above to create it!</div>';
  }

  function renderTrashModal() {
    const list = $('trashList');
    const items = [];
    for (const f of app.inv.folders.values()) {
      if (f.trashed) {
        items.push({ kind: 'F', id: f.id, title: `📁 ${f.name}`, sub: f.origRawPath || '(New folder)' });
      }
    }
    for (const it of app.inv.items.values()) {
      if (it.trashed) {
        items.push({ kind: 'I', id: it.id, title: `[${it.assetType}] ${it.name}`, sub: it.origRawPath });
      }
    }

    $('btnRestoreAllTrash').disabled = items.length === 0;
    if (!items.length) {
      list.innerHTML = '<div class="muted-text" style="padding:18px;text-align:center">Trash queue is empty.</div>';
      return;
    }

    list.innerHTML = items
      .map(
        (x) =>
          `<div class="trash-row">` +
            `<div class="review-row-info"><div class="review-row-title">${escapeHtml(x.title)}</div><div class="review-row-sub">${escapeHtml(x.sub)}</div></div>` +
            `<button class="btn btn-xs btn-secondary" data-restore-kind="${x.kind}" data-restore-id="${escapeHtml(x.id)}">↺ Restore</button>` +
          `</div>`
      )
      .join('');
  }

  function openExportModal() {
    rebuildExportModal();
    openModal('modalExport');
  }

  function rebuildExportModal() {
    updateTopBadges();
    const c = app.lastCompiled;

    $('exportSummaryPills').innerHTML =
      `<span class="tag tag-new">+${c.totals.mkdir} MKDIR</span>` +
      `<span class="tag tag-moved">→${c.totals.move} MOVE</span>` +
      `<span class="tag tag-trash">✕${c.totals.trash} TRASH</span>` +
      `<span class="tag tag-sys">${c.batches.length} ${c.batches.length === 1 ? 'Batch' : 'Batches'}</span>`;

    const warnEl = $('exportWarnings');
    if (c.warnings.length) {
      warnEl.innerHTML = '<strong>Warnings:</strong><br>' + c.warnings.map(escapeHtml).join('<br>');
      warnEl.classList.remove('hidden');
    } else {
      warnEl.classList.add('hidden');
    }

    if (app.activeBatchIndex > c.batches.length) app.activeBatchIndex = 1;

    // Render batch sidebar
    const sidebar = $('batchSidebar');
    sidebar.innerHTML = c.batches
      .map((b) => {
        const active = b.index === app.activeBatchIndex ? ' active' : '';
        const done = app.appliedBatches.has(b.index) ? ' done' : '';
        const doneMark = app.appliedBatches.has(b.index) ? '✅' : '';
        return (
          `<div class="batch-card${active}${done}" data-batch-idx="${b.index}">` +
            `<div class="batch-card-top"><span>Batch ${b.index} / ${b.totalBatches}</span><span>${doneMark}</span></div>` +
            `<div class="batch-card-meta">${b.actions.length} actions (${b.counts.mkdir}M · ${b.counts.move}→ · ${b.counts.trash}🗑)</div>` +
          `</div>`
        );
      })
      .join('');

    renderActiveBatchPreview();
    renderReviewChangesTab();
  }

  function renderActiveBatchPreview() {
    const c = app.lastCompiled;
    const b = c.batches[app.activeBatchIndex - 1] || c.batches[0];
    $('activeBatchTitle').textContent = `Batch ${b.index} of ${b.totalBatches}`;
    $('activeBatchMeta').textContent = ` — ${b.actions.length} actions (${b.counts.mkdir} MKDIR, ${b.counts.move} MOVE, ${b.counts.trash} TRASH)`;
    $('txtBatchOutput').value = b.text;
    $('chkActiveBatchDone').checked = app.appliedBatches.has(b.index);
  }

  function renderReviewChangesTab() {
    const host = $('reviewChangesList');
    const list = app.lastCompiled.changes;
    if (!list.length) {
      host.innerHTML = '<div class="muted-text" style="padding:20px;text-align:center">No pending changes yet.</div>';
      return;
    }
    host.innerHTML = list
      .slice(0, 1000)
      .map((ch) => {
        const tagCls = ch.op === 'MKDIR' ? 'tag-new' : ch.op === 'TRASH' ? 'tag-trash' : 'tag-moved';
        const btn =
          ch.op === 'MKDIR'
            ? `<button class="btn btn-xs btn-danger" data-del-new-folder="${escapeHtml(ch.id)}">Remove</button>`
            : `<button class="btn btn-xs btn-secondary" data-rev-key="${ch.isFolder ? 'F' : 'I'}:${escapeHtml(ch.id)}">↺ Revert</button>`;
        return (
          `<div class="review-row">` +
            `<span class="tag ${tagCls}">${ch.op}</span>` +
            `<div class="review-row-info"><div class="review-row-title">${escapeHtml(ch.label)}</div><div class="review-row-sub">${escapeHtml(ch.detail)}</div></div>` +
            btn +
          `</div>`
        );
      })
      .join('') +
      (list.length > 1000 ? `<div class="muted-text" style="padding:8px">Showing first 1,000 of ${formatNumber(list.length)} changes.</div>` : '');
  }

  // ---------------------------------------------------------------------------
  // Context Menu
  // ---------------------------------------------------------------------------
  function showContextMenu(x, y, items) {
    const menu = $('contextMenu');
    menu.innerHTML = items
      .map((it, idx) => {
        if (it.sep) return '<div class="ctx-sep"></div>';
        if (it.header) return `<div class="ctx-header">${escapeHtml(it.header)}</div>`;
        const cls = ['ctx-item', it.danger ? 'danger' : '', it.pinnedDest ? 'pinned-dest' : ''].filter(Boolean).join(' ');
        const titleAttr = it.title ? ` title="${escapeHtml(it.title)}"` : '';
        const subHtml = it.sub ? `<span class="ctx-item-sub">${escapeHtml(it.sub)}</span>` : '';
        return `<button class="${cls}" data-ctx-idx="${idx}"${titleAttr} ${it.disabled ? 'disabled' : ''}><span class="ctx-item-label">${escapeHtml(it.label)}</span>${subHtml}</button>`;
      })
      .join('');

    menu.classList.remove('hidden');
    const mw = menu.offsetWidth || 230;
    const mh = menu.offsetHeight || 200;
    menu.style.left = Math.max(8, Math.min(x, window.innerWidth - mw - 8)) + 'px';
    menu.style.top = Math.max(8, Math.min(y, window.innerHeight - mh - 8)) + 'px';

    menu.onclick = (e) => {
      const btn = e.target.closest('[data-ctx-idx]');
      if (!btn) return;
      const item = items[Number(btn.dataset.ctxIdx)];
      hideContextMenu();
      if (item && item.onClick) item.onClick();
    };
  }

  function hideContextMenu() {
    $('contextMenu').classList.add('hidden');
  }

  // ---------------------------------------------------------------------------
  // Event Wiring
  // ---------------------------------------------------------------------------
  function readFileAsText(file, cb) {
    const reader = new FileReader();
    reader.onload = () => cb(reader.result);
    reader.onerror = () => showToast('Failed to read file.');
    reader.readAsText(file, 'utf-8');
  }

  function initEvents() {
    // Modal close buttons & backdrop clicks
    document.querySelectorAll('[data-close]').forEach((btn) => {
      btn.addEventListener('click', () => closeModal(btn.dataset.close));
    });
    document.querySelectorAll('.modal-backdrop').forEach((bd) => {
      bd.addEventListener('mousedown', (e) => {
        if (e.target === bd) bd.classList.add('hidden');
      });
    });

    // Global click hides context menu
    document.addEventListener('click', (e) => {
      if (!e.target.closest('#contextMenu')) hideContextMenu();
    });

    // Welcome & Topbar Load/Save buttons
    $('btnLoadExport').addEventListener('click', () => {
      $('loadErrorMsg').classList.add('hidden');
      openModal('modalLoadExport');
    });
    $('btnWelcomePaste').addEventListener('click', () => {
      $('loadErrorMsg').classList.add('hidden');
      openModal('modalLoadExport');
      setTimeout(() => $('txtPasteExport').focus(), 20);
    });
    $('btnWelcomeFile').addEventListener('click', () => $('fileInputExport').click());
    $('btnPickExportFile').addEventListener('click', () => $('fileInputExport').click());
    $('btnWelcomeSession').addEventListener('click', () => $('fileInputSession').click());
    $('btnLoadSession').addEventListener('click', () => $('fileInputSession').click());
    $('btnSaveSession').addEventListener('click', saveSessionToJson);

    $('fileInputExport').addEventListener('change', (e) => {
      const f = e.target.files[0];
      e.target.value = '';
      if (!f) return;
      readFileAsText(f, (txt) => {
        try {
          loadExportText(txt, f.name);
          closeModal('modalLoadExport');
        } catch (err) {
          $('loadErrorMsg').textContent = err.message;
          $('loadErrorMsg').classList.remove('hidden');
          openModal('modalLoadExport');
        }
      });
    });

    $('fileInputSession').addEventListener('change', (e) => {
      const f = e.target.files[0];
      e.target.value = '';
      if (!f) return;
      readFileAsText(f, (txt) => {
        try {
          loadSessionFromJson(txt);
        } catch (err) {
          showToast('Session load error: ' + err.message);
        }
      });
    });

    $('btnParsePasted').addEventListener('click', () => {
      const txt = $('txtPasteExport').value;
      try {
        loadExportText(txt, 'pasted text');
        closeModal('modalLoadExport');
        $('txtPasteExport').value = '';
      } catch (err) {
        $('loadErrorMsg').textContent = err.message;
        $('loadErrorMsg').classList.remove('hidden');
      }
    });

    // Global file drag-and-drop overlay
    let fileDragDepth = 0;
    window.addEventListener('dragenter', (e) => {
      if (e.dataTransfer && Array.from(e.dataTransfer.types).includes('Files')) {
        fileDragDepth++;
        $('fileDropOverlay').classList.remove('hidden');
      }
    });
    window.addEventListener('dragleave', (e) => {
      if (e.dataTransfer && Array.from(e.dataTransfer.types).includes('Files')) {
        fileDragDepth = Math.max(0, fileDragDepth - 1);
        if (fileDragDepth === 0) $('fileDropOverlay').classList.add('hidden');
      }
    });
    window.addEventListener('dragover', (e) => {
      if (e.dataTransfer && Array.from(e.dataTransfer.types).includes('Files')) {
        e.preventDefault();
      }
    });
    window.addEventListener('drop', (e) => {
      if (e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files.length > 0) {
        e.preventDefault();
        fileDragDepth = 0;
        $('fileDropOverlay').classList.add('hidden');
        const file = e.dataTransfer.files[0];
        readFileAsText(file, (txt) => {
          try {
            if (file.name.toLowerCase().endsWith('.json')) loadSessionFromJson(txt);
            else loadExportText(txt, file.name);
          } catch (err) {
            showToast('Failed to open file: ' + err.message);
          }
        });
      }
    });

    // Undo/Redo & Modals
    $('btnUndo').addEventListener('click', performUndo);
    $('btnRedo').addEventListener('click', performRedo);
    $('btnNewRootFolder').addEventListener('click', () => openNewFolderModal(ROOT_ID));
    $('btnNewSubfolder').addEventListener('click', () => openNewFolderModal(app.currentFolderId));
    $('btnConfirmNewFolder').addEventListener('click', confirmNewFolder);
    $('inpNewFolderName').addEventListener('keydown', (e) => {
      if (e.key === 'Enter') confirmNewFolder();
    });

    $('btnMoveSelected').addEventListener('click', () => openMoveModal(Array.from(app.selectedKeys)));
    $('btnTrashSelected').addEventListener('click', () => doTrashEntries(Array.from(app.selectedKeys)));
    $('btnRevertSelected').addEventListener('click', () => doRevertEntries(Array.from(app.selectedKeys)));

    $('btnViewTrash').addEventListener('click', () => {
      renderTrashModal();
      openModal('modalTrash');
    });
    $('btnRestoreAllTrash').addEventListener('click', () => {
      const all = [];
      for (const f of app.inv.folders.values()) if (f.trashed) all.push({ kind: 'F', id: f.id });
      for (const it of app.inv.items.values()) if (it.trashed) all.push({ kind: 'I', id: it.id });
      doRestoreTrash(all);
    });
    $('trashList').addEventListener('click', (e) => {
      const btn = e.target.closest('[data-restore-id]');
      if (!btn) return;
      doRestoreTrash([{ kind: btn.dataset.restoreKind, id: btn.dataset.restoreId }]);
    });

    $('btnExportScript').addEventListener('click', openExportModal);

    // Tree Controls
    $('btnExpandAll').addEventListener('click', () => {
      if (!app.inv) return;
      for (const f of app.inv.folders.values()) if (!f.trashed) app.expanded.add(f.id);
      rebuildTreeVisible();
    });
    $('btnCollapseAll').addEventListener('click', () => {
      app.expanded = new Set([ROOT_ID]);
      rebuildTreeVisible();
    });
    $('treeSearchInput').addEventListener('input', () => {
      $('treeViewport').scrollTop = 0;
      rebuildTreeVisible();
    });
    $('chkTreeModifiedOnly').addEventListener('change', () => {
      $('treeViewport').scrollTop = 0;
      rebuildTreeVisible();
    });

    // Virtual Scroll Handlers
    $('treeViewport').addEventListener('scroll', renderTreeVirtual);
    $('listViewport').addEventListener('scroll', renderListVirtual);
    window.addEventListener('resize', () => {
      if (!app.inv) return;
      renderTreeVirtual();
      renderListVirtual();
    });

    // Left Tree Click, DblClick, Context Menu & Drag-Drop
    $('treeRows').addEventListener('click', (e) => {
      const chev = e.target.closest('[data-toggle-fid]');
      if (chev && chev.textContent) {
        const fid = chev.dataset.toggleFid;
        if (app.expanded.has(fid)) app.expanded.delete(fid);
        else app.expanded.add(fid);
        rebuildTreeVisible();
        return;
      }
      const row = e.target.closest('.tree-row');
      if (!row) return;
      navigateToFolder(row.dataset.fid);
    });

    $('treeRows').addEventListener('dblclick', (e) => {
      const row = e.target.closest('.tree-row');
      if (!row) return;
      const fid = row.dataset.fid;
      if (app.expanded.has(fid)) app.expanded.delete(fid);
      else app.expanded.add(fid);
      rebuildTreeVisible();
    });

    $('treeRows').addEventListener('contextmenu', (e) => {
      const row = e.target.closest('.tree-row');
      if (!row) return;
      e.preventDefault();
      const fid = row.dataset.fid;
      const f = app.inv.folders.get(fid);
      if (!f) return;
      const isMod = !f.isRoot && !f.isNew && f.parentId !== f.origParentId;
      const canMoveThis = !f.isRoot && !f.isSystem && !f.isProtected && !folderHasProtectedAncestor(f.parentId);
      const pinnedMoveItems = canMoveThis ? buildPinnedContextItems(['F:' + fid]) : [];
      const pinned = isPinnedDest(fid);

      showContextMenu(e.clientX, e.clientY, [
        ...pinnedMoveItems,
        {
          label: pinned ? '📌 Unpin Move Destination' : '📌 Pin Folder as Destination',
          onClick: () => togglePinnedDest(fid),
        },
        { label: '📁 New Subfolder Here', onClick: () => openNewFolderModal(fid) },
        ...(f.isNew
          ? [
              {
                label: '✏️ Rename New Folder',
                onClick: () => {
                  const next = prompt('Rename new folder:', f.name);
                  if (next === null) return;
                  const clean = next.trim();
                  if (!clean || clean.includes('/') || clean.includes('\\')) {
                    showToast('Folder name cannot be empty or contain "/" or "\\".');
                    return;
                  }
                  f.name = clean;
                  refreshAllUI();
                  showToast(`Renamed to "${clean}"`);
                },
              },
            ]
          : []),
        {
          label: '➜ Move Folder To…',
          disabled: !canMoveThis,
          onClick: () => openMoveModal(['F:' + fid]),
        },
        {
          label: f.isProtected ? '🔓 Unlock (Allow Editing)' : '🛡️ Lock (Do-Not-Touch)',
          disabled: f.isRoot || f.isSystem,
          onClick: () => {
            f.isProtected = !f.isProtected;
            refreshAllUI();
            showToast(f.isProtected ? `Locked "${f.name}" (Do-Not-Touch)` : `Unlocked "${f.name}"`);
          },
        },
        { sep: true },
        {
          label: '↺ Revert to Original Location',
          disabled: !isMod,
          onClick: () => doRevertEntries(['F:' + fid]),
        },
        {
          label: '🗑 Stage for TRASH',
          danger: true,
          disabled: f.isRoot || f.isSystem || f.isProtected,
          onClick: () => doTrashEntries(['F:' + fid]),
        },
      ]);
    });

    // Drag start from tree folder
    $('treeRows').addEventListener('dragstart', (e) => {
      const row = e.target.closest('.tree-row');
      if (!row) return;
      const fid = row.dataset.fid;
      if (isEntryProtected('F', fid)) {
        e.preventDefault();
        return;
      }
      app.dragPayload = { keys: ['F:' + fid] };
      e.dataTransfer.effectAllowed = 'move';
      e.dataTransfer.setData('text/plain', 'F:' + fid);
    });

    // Drop target on tree folders
    let activeDropRow = null;
    function clearDropHighlight() {
      if (activeDropRow) {
        activeDropRow.classList.remove('drop-target');
        activeDropRow = null;
      }
    }

    $('treeRows').addEventListener('dragover', (e) => {
      if (!app.dragPayload) return;
      const row = e.target.closest('.tree-row');
      if (!row) return;
      e.preventDefault();
      e.dataTransfer.dropEffect = 'move';
      if (activeDropRow !== row) {
        clearDropHighlight();
        activeDropRow = row;
        row.classList.add('drop-target');
      }
    });
    $('treeRows').addEventListener('dragleave', (e) => {
      if (!e.relatedTarget || !e.relatedTarget.closest('#treeRows')) clearDropHighlight();
    });
    $('treeRows').addEventListener('drop', (e) => {
      if (!app.dragPayload) return;
      const row = e.target.closest('.tree-row');
      clearDropHighlight();
      if (!row) return;
      e.preventDefault();
      const destFid = row.dataset.fid;
      const keys = app.dragPayload.keys;
      app.dragPayload = null;
      doMoveEntries(keys, destFid);
    });

    // Right Pane Breadcrumbs & Filters
    $('breadcrumbs').addEventListener('click', (e) => {
      const btn = e.target.closest('[data-crumb-fid]');
      if (!btn) return;
      navigateToFolder(btn.dataset.crumbFid);
    });

    let searchDebounce = null;
    $('listSearchInput').addEventListener('input', () => {
      clearTimeout(searchDebounce);
      searchDebounce = setTimeout(() => {
        $('listViewport').scrollTop = 0;
        rebuildListVisible();
      }, 90);
    });
    $('btnClearSearch').addEventListener('click', () => {
      $('listSearchInput').value = '';
      rebuildListVisible();
      $('listSearchInput').focus();
    });
    ['selSearchScope', 'selKindFilter', 'selTypeFilter', 'chkRegexSearch', 'chkHideProtected'].forEach((id) => {
      $(id).addEventListener('change', () => {
        $('listViewport').scrollTop = 0;
        rebuildListVisible();
      });
    });

    // Sorting columns
    document.querySelectorAll('.sortable').forEach((col) => {
      col.addEventListener('click', () => {
        const f = col.dataset.sort;
        if (app.sortField === f) app.sortAsc = !app.sortAsc;
        else {
          app.sortField = f;
          app.sortAsc = true;
        }
        rebuildListVisible();
      });
    });

    // Select All Visible
    $('chkSelectAllVisible').addEventListener('change', (e) => {
      if (e.target.checked) {
        for (const r of app.listVisible) app.selectedKeys.add(r.key);
      } else {
        for (const r of app.listVisible) app.selectedKeys.delete(r.key);
      }
      renderListVirtual();
      updateSelectionButtons();
    });

    // Right List Click, Multi-Select, DblClick, Action Buttons, Context Menu & Drag-Drop
    $('listRows').addEventListener('click', (e) => {
      const actBtn = e.target.closest('[data-act]');
      if (actBtn) {
        const key = actBtn.dataset.key;
        if (actBtn.dataset.act === 'move') openMoveModal([key]);
        else if (actBtn.dataset.act === 'trash') doTrashEntries([key]);
        return;
      }

      const row = e.target.closest('.list-row');
      if (!row) return;
      const idx = Number(row.dataset.idx);
      const key = row.dataset.key;
      const isCheckbox = e.target.classList.contains('row-chk');

      if (e.shiftKey && app.lastClickedIndex >= 0) {
        const lo = Math.min(app.lastClickedIndex, idx);
        const hi = Math.max(app.lastClickedIndex, idx);
        if (!e.ctrlKey && !e.metaKey) app.selectedKeys.clear();
        for (let k = lo; k <= hi; k++) {
          if (app.listVisible[k]) app.selectedKeys.add(app.listVisible[k].key);
        }
      } else if (e.ctrlKey || e.metaKey || isCheckbox) {
        if (app.selectedKeys.has(key)) app.selectedKeys.delete(key);
        else app.selectedKeys.add(key);
        app.lastClickedIndex = idx;
      } else {
        app.selectedKeys.clear();
        app.selectedKeys.add(key);
        app.lastClickedIndex = idx;
      }
      renderListVirtual();
      updateSelectionButtons();
    });

    $('listRows').addEventListener('dblclick', (e) => {
      const row = e.target.closest('.list-row');
      if (!row) return;
      if (row.dataset.kind === 'F') {
        navigateToFolder(row.dataset.id);
      }
    });

    $('listRows').addEventListener('contextmenu', (e) => {
      const row = e.target.closest('.list-row');
      if (!row) return;
      e.preventDefault();
      const key = row.dataset.key;
      if (!app.selectedKeys.has(key)) {
        app.selectedKeys.clear();
        app.selectedKeys.add(key);
        renderListVirtual();
        updateSelectionButtons();
      }
      const keys = Array.from(app.selectedKeys);
      const isSingleFolder = keys.length === 1 && row.dataset.kind === 'F';
      const f = isSingleFolder ? app.inv.folders.get(row.dataset.id) : null;

      // Only show "Pinned Folders" quick-move section if at least 1 selected entry is movable
      const hasMovable = keys.some((k) => !isEntryProtected(k[0], k.slice(2)));
      const items = hasMovable ? buildPinnedContextItems(keys) : [];

      if (isSingleFolder && f) {
        const pinned = isPinnedDest(f.id);
        items.push({
          label: pinned ? '📌 Unpin Move Destination' : '📌 Pin Folder as Destination',
          onClick: () => togglePinnedDest(f.id),
        });
        items.push({ label: '📂 Open Folder', onClick: () => navigateToFolder(f.id) });
        items.push({ label: '📁 New Subfolder Inside', onClick: () => openNewFolderModal(f.id) });
        items.push({ sep: true });
      }
      items.push({
        label: `➜ Move ${keys.length} Selected To…`,
        disabled: !hasMovable,
        onClick: () => openMoveModal(keys),
      });
      if (isSingleFolder && f && !f.isSystem) {
        items.push({
          label: f.isProtected ? '🔓 Unlock (Allow Editing)' : '🛡️ Lock (Do-Not-Touch)',
          onClick: () => {
            f.isProtected = !f.isProtected;
            refreshAllUI();
            showToast(f.isProtected ? `Locked "${f.name}" (Do-Not-Touch)` : `Unlocked "${f.name}"`);
          },
        });
      }
      items.push({ label: '↺ Revert Selected Changes', onClick: () => doRevertEntries(keys) });
      items.push({ sep: true });
      items.push({
        label: `🗑 Stage ${keys.length} for TRASH`,
        danger: true,
        disabled: !hasMovable,
        onClick: () => doTrashEntries(keys),
      });

      showContextMenu(e.clientX, e.clientY, items);
    });

    // Drag start from right list (moves all selected if dragged row is selected!)
    $('listRows').addEventListener('dragstart', (e) => {
      const row = e.target.closest('.list-row');
      if (!row) return;
      const key = row.dataset.key;
      let keys;
      if (app.selectedKeys.has(key)) {
        keys = Array.from(app.selectedKeys);
      } else {
        keys = [key];
        app.selectedKeys.clear();
        app.selectedKeys.add(key);
        renderListVirtual();
        updateSelectionButtons();
      }
      app.dragPayload = { keys };
      e.dataTransfer.effectAllowed = 'move';
      e.dataTransfer.setData('text/plain', `${keys.length} item(s)`);
    });

    // Drop onto subfolder rows inside right list
    $('listRows').addEventListener('dragover', (e) => {
      if (!app.dragPayload) return;
      const row = e.target.closest('.list-row[data-kind="F"]');
      if (!row) {
        clearDropHighlight();
        return;
      }
      e.preventDefault();
      e.dataTransfer.dropEffect = 'move';
      if (activeDropRow !== row) {
        clearDropHighlight();
        activeDropRow = row;
        row.classList.add('drop-target');
      }
    });
    $('listRows').addEventListener('drop', (e) => {
      if (!app.dragPayload) return;
      const row = e.target.closest('.list-row[data-kind="F"]');
      clearDropHighlight();
      if (!row) return;
      e.preventDefault();
      const destFid = row.dataset.id;
      const keys = app.dragPayload.keys;
      app.dragPayload = null;
      doMoveEntries(keys, destFid);
    });
    window.addEventListener('dragend', () => {
      app.dragPayload = null;
      clearDropHighlight();
    });

    // Quick Move chips at bottom right (including inline unpin '✕' on pinned chips)
    $('quickTargetsList').addEventListener('click', (e) => {
      const unpinBtn = e.target.closest('[data-unpin-dest]');
      if (unpinBtn) {
        e.stopPropagation();
        togglePinnedDest(unpinBtn.dataset.unpinDest);
        return;
      }
      const chip = e.target.closest('[data-quick-dest]');
      if (!chip) return;
      if (!app.selectedKeys.size) {
        showToast('Select one or more items/folders first, then click a Quick Move folder.');
        return;
      }
      doMoveEntries(Array.from(app.selectedKeys), chip.dataset.quickDest);
    });

    // Move To Modal events
    $('inpMoveSearch').addEventListener('input', () => {
      app.moveHighlightIdx = 0;
      renderMovePickerResults();
    });
    $('inpMoveSearch').addEventListener('keydown', (e) => {
      if (e.key === 'ArrowDown') {
        e.preventDefault();
        if (app.moveFlatOptions.length) {
          app.moveHighlightIdx = (app.moveHighlightIdx + 1) % app.moveFlatOptions.length;
          renderMovePickerResults();
        }
      } else if (e.key === 'ArrowUp') {
        e.preventDefault();
        if (app.moveFlatOptions.length) {
          app.moveHighlightIdx = (app.moveHighlightIdx - 1 + app.moveFlatOptions.length) % app.moveFlatOptions.length;
          renderMovePickerResults();
        }
      } else if (e.key === 'Enter') {
        e.preventDefault();
        if (app.moveFlatOptions.length > 0 && app.moveFlatOptions[app.moveHighlightIdx]) {
          const destId = app.moveFlatOptions[app.moveHighlightIdx].id;
          closeModal('modalMoveTo');
          doMoveEntries(app.moveTargetKeys, destId);
        } else if (!$('moveCreateHint').classList.contains('hidden')) {
          $('btnMoveCreateAndGo').click();
        }
      }
    });

    $('modalMoveTo').addEventListener('click', (e) => {
      const item = e.target.closest('[data-pick-dest]');
      if (!item) return;
      const destId = item.dataset.pickDest;
      closeModal('modalMoveTo');
      doMoveEntries(app.moveTargetKeys, destId);
    });

    $('btnMoveCreateAndGo').addEventListener('click', () => {
      const rawPath = $('inpMoveSearch').value.trim();
      if (!rawPath) return;
      try {
        const { finalId, createdNodes } = ensureNestedFolder(ROOT_ID, rawPath);
        closeModal('modalMoveTo');
        doMoveEntries(app.moveTargetKeys, finalId, createdNodes.map((n) => Object.assign({}, n)));
      } catch (err) {
        showToast(err.message);
      }
    });

    // Export Modal events
    ['selBatchSize', 'chkIncludeComments', 'chkUuidDestinations'].forEach((id) => {
      $(id).addEventListener('change', () => {
        app.appliedBatches.clear();
        app.activeBatchIndex = 1;
        rebuildExportModal();
      });
    });

    $('tabExportBatches').addEventListener('click', () => {
      $('tabExportBatches').classList.add('active');
      $('tabExportReview').classList.remove('active');
      $('exportBatchesView').classList.remove('hidden');
      $('exportReviewView').classList.add('hidden');
    });
    $('tabExportReview').addEventListener('click', () => {
      $('tabExportReview').classList.add('active');
      $('tabExportBatches').classList.remove('active');
      $('exportReviewView').classList.remove('hidden');
      $('exportBatchesView').classList.add('hidden');
    });

    $('batchSidebar').addEventListener('click', (e) => {
      const card = e.target.closest('[data-batch-idx]');
      if (!card) return;
      app.activeBatchIndex = Number(card.dataset.batchIdx);
      rebuildExportModal();
    });

    $('chkActiveBatchDone').addEventListener('change', (e) => {
      if (e.target.checked) app.appliedBatches.add(app.activeBatchIndex);
      else app.appliedBatches.delete(app.activeBatchIndex);
      rebuildExportModal();
    });

    $('btnCopyActiveBatch').addEventListener('click', () => {
      const txt = $('txtBatchOutput').value;
      copyText(txt, `Copied Batch ${app.activeBatchIndex} to clipboard!`);
    });
    $('btnDownloadActiveBatch').addEventListener('click', () => {
      const b = app.lastCompiled.batches[app.activeBatchIndex - 1];
      if (!b) return;
      triggerDownload(new Blob([b.text], { type: 'text/plain;charset=utf-8' }), `slipstream_sort_batch_${b.index}_of_${b.totalBatches}.txt`);
    });
    $('btnCopyAllScript').addEventListener('click', () => {
      copyText(app.lastCompiled.fullText, 'Copied entire script to clipboard!');
    });
    $('btnDownloadAllScript').addEventListener('click', () => {
      triggerDownload(new Blob([app.lastCompiled.fullText], { type: 'text/plain;charset=utf-8' }), `slipstream_sort_full_${new Date().toISOString().slice(0, 10)}.txt`);
    });

    $('reviewChangesList').addEventListener('click', (e) => {
      const revBtn = e.target.closest('[data-rev-key]');
      if (revBtn) {
        doRevertEntries([revBtn.dataset.revKey]);
        rebuildExportModal();
        return;
      }
      const delNew = e.target.closest('[data-del-new-folder]');
      if (delNew) {
        const fid = delNew.dataset.delNewFolder;
        const f = app.inv.folders.get(fid);
        if (!f || !f.isNew) return;
        const c = app.folderCounts.get(fid) || { folders: 0, items: 0 };
        if (c.folders > 0 || c.items > 0) {
          showToast('Move or revert items inside this new folder first before removing it.');
          return;
        }
        const p = app.inv.folders.get(f.parentId);
        if (p) removeFromArray(p.childFolderIds, fid);
        app.inv.folders.delete(fid);
        if (app.currentFolderId === fid) app.currentFolderId = f.parentId || ROOT_ID;
        refreshAllUI();
        rebuildExportModal();
        showToast(`Removed new folder "${f.name}"`);
      }
    });

    // Pane Resizable Splitter
    const splitter = $('paneSplitter');
    const leftPane = $('leftPane');
    let resizing = false;
    splitter.addEventListener('mousedown', () => {
      resizing = true;
      splitter.classList.add('dragging');
    });
    window.addEventListener('mousemove', (e) => {
      if (!resizing) return;
      const w = Math.max(220, Math.min(window.innerWidth * 0.6, e.clientX));
      leftPane.style.width = w + 'px';
    });
    window.addEventListener('mouseup', () => {
      if (!resizing) return;
      resizing = false;
      splitter.classList.remove('dragging');
    });

    // Global Keyboard Shortcuts
    document.addEventListener('keydown', (e) => {
      const inInput = ['INPUT', 'TEXTAREA', 'SELECT'].includes(document.activeElement.tagName);

      if (e.key === 'Escape') {
        hideContextMenu();
        document.querySelectorAll('.modal-backdrop:not(.hidden)').forEach((m) => m.classList.add('hidden'));
        return;
      }

      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z' && !inInput) {
        e.preventDefault();
        if (e.shiftKey) performRedo();
        else performUndo();
        return;
      }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'y' && !inInput) {
        e.preventDefault();
        performRedo();
        return;
      }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'f' && app.inv) {
        e.preventDefault();
        $('listSearchInput').focus();
        $('listSearchInput').select();
        return;
      }

      if (inInput || !app.inv) return;
      // Don't fire list shortcuts when a modal is open
      if (document.querySelector('.modal-backdrop:not(.hidden)')) return;

      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'a') {
        e.preventDefault();
        for (const r of app.listVisible) app.selectedKeys.add(r.key);
        renderListVirtual();
        updateSelectionButtons();
      } else if (e.key.toLowerCase() === 'm' && app.selectedKeys.size > 0) {
        e.preventDefault();
        openMoveModal(Array.from(app.selectedKeys));
      } else if (e.key.toLowerCase() === 'n') {
        e.preventDefault();
        openNewFolderModal(app.currentFolderId);
      } else if (e.key === 'Delete' && app.selectedKeys.size > 0) {
        e.preventDefault();
        doTrashEntries(Array.from(app.selectedKeys));
      }
    });
  }

  function copyText(text, okMsg) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(
        () => showToast(okMsg),
        () => fallbackCopy(text, okMsg)
      );
    } else {
      fallbackCopy(text, okMsg);
    }
  }

  function fallbackCopy(text, okMsg) {
    const ta = document.createElement('textarea');
    ta.value = text;
    ta.style.position = 'fixed';
    ta.style.left = '-9999px';
    document.body.appendChild(ta);
    ta.select();
    try {
      document.execCommand('copy');
      showToast(okMsg);
    } catch (_e) {
      showToast('Clipboard copy blocked — please press Ctrl+C inside the text box.');
    }
    ta.remove();
  }

  document.addEventListener('DOMContentLoaded', initEvents);
})(window);
