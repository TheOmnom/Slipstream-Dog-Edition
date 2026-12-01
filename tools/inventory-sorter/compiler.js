(function (global) {
  'use strict';

  const NS = (global.SlipstreamSorter = global.SlipstreamSorter || {});

  /**
   * Compiles the current virtual inventory state into exact, minimal, dependency-safe
   * Slipstream Scripted Input actions (MKDIR, MOVE, TRASH), split into configurable batches.
   *
   * Matches Slipstream's inventory_organizer.cpp rules:
   *  - MKDIR <path> creates missing folder chains top-down against original snapshot paths + prior MKDIRs.
   *  - MOVE <source_uuid> -> <dest_path_or_uuid> moves folders/items by UUID.
   *  - TRASH <source_uuid> moves folders/items to Trash (reversible).
   *  - Never emits inline '#' comments on action lines (full-line '#' comments only).
   *
   * Key edge case handled automatically:
   *  - If a NEW folder is created inside an EXISTING folder X that is ALSO moved,
   *    we emit `MKDIR <X's original path> / NewSub` and `MOVE <child> -> <X's original path> / NewSub`
   *    BEFORE `MOVE <X_uuid> -> <X's destination>` so everything succeeds in ONE Slipstream run!
   *  - If an EXISTING destination folder was moved, has a duplicate path, or has '/' in an ancestor name,
   *    we emit its exact UUID (`MOVE <src_uuid> -> <dest_uuid>`) so Slipstream resolves it unambiguously!
   */
  function compileSlipstreamScript(state, options) {
    const opts = Object.assign(
      {
        batchSize: 200,
        includeComments: true,
        forceUuidDestinations: false,
      },
      options || {}
    );

    const ROOT_ID = NS.ROOT_ID;
    const warnings = [];
    const changes = []; // Human-readable list for Review/Revert tab

    // Helper: check if any ancestor of a folder (strictly above it) is trashed
    function hasTrashedAncestor(folderId) {
      let cur = folderId;
      let guard = 0;
      while (cur && cur !== ROOT_ID && guard++ < 128) {
        const f = state.folders.get(cur);
        if (!f) return false;
        if (f.parentId && f.parentId !== ROOT_ID) {
          const p = state.folders.get(f.parentId);
          if (p && p.trashed) return true;
        }
        cur = f.parentId;
      }
      return false;
    }

    // Helper: check if any ancestor of folderId (including itself) has '/' in its name
    function pathHasInternalSlash(folderId) {
      let cur = folderId;
      let guard = 0;
      while (cur && cur !== ROOT_ID && guard++ < 128) {
        const f = state.folders.get(cur);
        if (!f) break;
        if (f.hasSlashInName || f.name.includes('/') || f.name.includes('\\')) return true;
        cur = f.parentId;
      }
      return false;
    }

    // Helper: get path to use for MKDIR / referencing a NEW folder at Slipstream parse time.
    // Walks up until it hits an EXISTING folder (or root), then uses that existing folder's
    // ORIGINAL path so Slipstream finds it before any MOVEs execute!
    function getPreMovePathForNewFolder(folderId) {
      const newSegs = [];
      let cur = folderId;
      let guard = 0;
      while (cur && cur !== ROOT_ID && guard++ < 128) {
        const f = state.folders.get(cur);
        if (!f) break;
        if (!f.isNew) {
          // Existing folder anchor
          if (f.hasSlashInName || (f.origRawPath && origChainHasSlash(f.id))) {
            return {
              ok: false,
              reason: `Cannot MKDIR inside "${f.origRawPath}" because an existing ancestor folder name contains "/" (Slipstream splits MKDIR paths on "/").`,
            };
          }
          const origNorm = NS.normalizeSlipstreamPath(f.origRawPath);
          if ((state.origPathCounts.get(origNorm) || 0) > 1) {
            warnings.push(
              `Note: "${f.origRawPath}" has duplicate folder names in your export; MKDIR will target the first matching folder.`
            );
          }
          const full = f.origRawPath ? f.origRawPath + ' / ' + newSegs.reverse().join(' / ') : newSegs.reverse().join(' / ');
          return { ok: true, path: full, anchorMoved: f.parentId !== f.origParentId };
        }
        newSegs.push(f.name);
        cur = f.parentId;
      }
      return { ok: true, path: newSegs.reverse().join(' / '), anchorMoved: false };
    }

    function origChainHasSlash(existingFolderId) {
      let cur = existingFolderId;
      let guard = 0;
      while (cur && cur !== ROOT_ID && guard++ < 128) {
        const f = state.folders.get(cur);
        if (!f) break;
        if (f.hasSlashInName) return true;
        cur = f.origParentId;
      }
      return false;
    }

    // Helper: resolve destination token for a MOVE command
    function resolveDestToken(destFolderId) {
      if (!destFolderId || destFolderId === ROOT_ID) {
        return { ok: true, token: 'My Inventory', display: 'My Inventory', isNewDest: false, anchorMoved: false };
      }
      const df = state.folders.get(destFolderId);
      if (!df) return { ok: false, reason: 'Destination folder not found' };

      const curDisplay = NS.getFolderDisplayPath(state, destFolderId);

      if (df.isNew) {
        const r = getPreMovePathForNewFolder(destFolderId);
        if (!r.ok) return r;
        return {
          ok: true,
          token: r.path,
          display: curDisplay,
          isNewDest: true,
          anchorMoved: r.anchorMoved,
        };
      }

      // Existing folder: decide whether to emit UUID or readable path
      const origNorm = NS.normalizeSlipstreamPath(df.origRawPath);
      const isDup = (state.origPathCounts.get(origNorm) || 0) > 1;
      const wasMoved = df.parentId !== df.origParentId;
      const hasSlash = origChainHasSlash(df.id);

      if (opts.forceUuidDestinations || isDup || wasMoved || hasSlash) {
        return {
          ok: true,
          token: df.uuid,
          display: curDisplay,
          isNewDest: false,
          usedUuid: true,
          anchorMoved: false,
        };
      }
      return {
        ok: true,
        token: df.origRawPath,
        display: curDisplay,
        isNewDest: false,
        usedUuid: false,
        anchorMoved: false,
      };
    }

    // 1. Collect MKDIR actions (top-down DFS over live non-trashed new folders)
    const mkdirActions = [];
    const emittedMkdirNorms = new Set();

    function collectNewFoldersDFS(fid) {
      const f = state.folders.get(fid);
      if (!f || f.trashed) return;
      for (const subId of f.childFolderIds) {
        const sub = state.folders.get(subId);
        if (!sub || sub.trashed) continue;
        if (sub.isNew) {
          const res = getPreMovePathForNewFolder(sub.id);
          if (!res.ok) {
            warnings.push(res.reason);
          } else {
            const norm = NS.normalizeSlipstreamPath(res.path);
            if (!emittedMkdirNorms.has(norm)) {
              emittedMkdirNorms.add(norm);
              const curDisp = NS.getFolderDisplayPath(state, sub.id);
              mkdirActions.push({
                op: 'MKDIR',
                targetId: sub.id,
                isFolder: true,
                path: res.path,
                displayPath: curDisp,
                line: `MKDIR ${res.path}`,
                comment: res.path !== curDisp ? `# Creates "${curDisp}" (anchor moves below)` : null,
              });
              changes.push({
                op: 'MKDIR',
                id: sub.id,
                isFolder: true,
                label: sub.name,
                detail: curDisp,
              });
            }
          }
        }
        collectNewFoldersDFS(subId);
      }
    }
    collectNewFoldersDFS(ROOT_ID);

    // 2. Collect MOVE actions (existing folders & items whose parentId !== origParentId and not trashed)
    // Order carefully:
    //   a) Moves INTO new folders whose existing anchor folder also moved (must run BEFORE anchor moves!)
    //   b) All other moves (sorted by destination display path for neat, human-readable batches!)
    const preAnchorMoves = [];
    const regularMoves = [];

    // Existing folders that moved
    for (const f of state.folders.values()) {
      if (f.isRoot || f.isNew || f.isSystem) continue;
      if (f.trashed || hasTrashedAncestor(f.id)) continue;
      if (f.parentId === f.origParentId) continue;

      const dst = resolveDestToken(f.parentId);
      if (!dst.ok) {
        warnings.push(`Skipped MOVE for folder "${f.name}": ${dst.reason}`);
        continue;
      }

      const act = {
        op: 'MOVE',
        targetId: f.id,
        isFolder: true,
        srcName: f.name,
        origPath: f.origRawPath,
        destDisplay: dst.display,
        destToken: dst.token,
        line: `MOVE ${f.uuid} -> ${dst.token}`,
        comment: `# [Folder] ${f.origRawPath} -> ${dst.display}`,
      };

      if (dst.anchorMoved) preAnchorMoves.push(act);
      else regularMoves.push(act);

      changes.push({
        op: 'MOVE',
        id: f.id,
        isFolder: true,
        label: f.name,
        detail: `${f.origRawPath}  →  ${dst.display}`,
      });
    }

    // Existing items that moved
    for (const it of state.items.values()) {
      if (it.trashed) continue;
      const curParent = state.folders.get(it.parentId);
      if (!curParent || curParent.trashed || hasTrashedAncestor(curParent.id)) continue;
      if (it.parentId === it.origParentId) continue;

      const dst = resolveDestToken(it.parentId);
      if (!dst.ok) {
        warnings.push(`Skipped MOVE for item "${it.name}": ${dst.reason}`);
        continue;
      }

      const act = {
        op: 'MOVE',
        targetId: it.id,
        isFolder: false,
        srcName: it.name,
        origPath: it.origRawPath,
        destDisplay: dst.display,
        destToken: dst.token,
        line: `MOVE ${it.uuid} -> ${dst.token}`,
        comment: `# [${it.assetType}] ${it.origRawPath} -> ${dst.display}`,
      };

      if (dst.anchorMoved) preAnchorMoves.push(act);
      else regularMoves.push(act);

      changes.push({
        op: 'MOVE',
        id: it.id,
        isFolder: false,
        label: it.name,
        detail: `${it.origRawPath}  →  ${dst.display}`,
      });
    }

    // Sort regular moves nicely by destination display path, folders before items, then name
    const moveSorter = (a, b) => {
      const dc = a.destDisplay.localeCompare(b.destDisplay, undefined, { sensitivity: 'base' });
      if (dc !== 0) return dc;
      if (a.isFolder !== b.isFolder) return a.isFolder ? -1 : 1;
      return a.srcName.localeCompare(b.srcName, undefined, { sensitivity: 'base' });
    };
    preAnchorMoves.sort(moveSorter);
    regularMoves.sort(moveSorter);

    // 3. Collect TRASH actions (only top-level trashed existing folders/items; skip children inside trashed folders)
    const trashActions = [];
    for (const f of state.folders.values()) {
      if (f.isRoot || f.isNew || f.isSystem) continue;
      if (!f.trashed) continue;
      if (hasTrashedAncestor(f.id)) continue;

      trashActions.push({
        op: 'TRASH',
        targetId: f.id,
        isFolder: true,
        srcName: f.name,
        origPath: f.origRawPath,
        line: `TRASH ${f.uuid}`,
        comment: `# [Folder] ${f.origRawPath}`,
      });
      changes.push({
        op: 'TRASH',
        id: f.id,
        isFolder: true,
        label: f.name,
        detail: f.origRawPath,
      });
    }

    for (const it of state.items.values()) {
      if (!it.trashed) continue;
      const p = state.folders.get(it.parentId);
      if (p && (p.trashed || hasTrashedAncestor(p.id))) continue;

      trashActions.push({
        op: 'TRASH',
        targetId: it.id,
        isFolder: false,
        srcName: it.name,
        origPath: it.origRawPath,
        line: `TRASH ${it.uuid}`,
        comment: `# [${it.assetType}] ${it.origRawPath}`,
      });
      changes.push({
        op: 'TRASH',
        id: it.id,
        isFolder: false,
        label: it.name,
        detail: it.origRawPath,
      });
    }

    trashActions.sort((a, b) => a.origPath.localeCompare(b.origPath, undefined, { sensitivity: 'base' }));

    // Combine in exact execution-safe order
    const allActions = [...mkdirActions, ...preAnchorMoves, ...regularMoves, ...trashActions];

    // 4. Split into batches/steps
    const batchSize = opts.batchSize > 0 ? opts.batchSize : allActions.length || 1;
    const batches = [];

    if (allActions.length === 0) {
      batches.push({
        index: 1,
        totalBatches: 1,
        actions: [],
        counts: { mkdir: 0, move: 0, trash: 0 },
        text: '# No pending changes yet.\n# Create folders, drag-and-drop or move items, or trash items to generate a Slipstream script.\n',
      });
    } else {
      const totalBatches = Math.ceil(allActions.length / batchSize);
      for (let b = 0; b < totalBatches; b++) {
        const slice = allActions.slice(b * batchSize, (b + 1) * batchSize);
        const counts = { mkdir: 0, move: 0, trash: 0 };
        for (const a of slice) {
          if (a.op === 'MKDIR') counts.mkdir++;
          else if (a.op === 'MOVE') counts.move++;
          else if (a.op === 'TRASH') counts.trash++;
        }

        const lines = [];
        lines.push('# =====================================================================');
        lines.push(
          `# Slipstream Inventory Organizer — Batch ${b + 1} of ${totalBatches} (${slice.length} action${slice.length === 1 ? '' : 's'})`
        );
        lines.push(
          `# Actions: ${counts.mkdir} MKDIR | ${counts.move} MOVE | ${counts.trash} TRASH`
        );
        lines.push('# Open Organizer on: My Inventory -> Scripted Input -> Paste -> Run Script');
        lines.push('# =====================================================================');
        lines.push('');

        let currentGroup = '';
        for (const a of slice) {
          const groupKey =
            a.op === 'MKDIR'
              ? 'New Folders (MKDIR)'
              : a.op === 'TRASH'
                ? 'Move to Trash (TRASH)'
                : `Move to: ${a.destDisplay}`;

          if (opts.includeComments && groupKey !== currentGroup) {
            if (currentGroup) lines.push('');
            lines.push(`# === ${groupKey} ===`);
            currentGroup = groupKey;
          }

          if (opts.includeComments && a.comment) {
            lines.push(a.comment);
          }
          lines.push(a.line);
        }

        batches.push({
          index: b + 1,
          totalBatches,
          actions: slice,
          counts,
          text: lines.join('\n') + '\n',
        });
      }
    }

    // Build full combined script text
    const fullText =
      batches.length === 1
        ? batches[0].text
        : batches
            .map((bt) => bt.text.trimEnd())
            .join('\n\n') + '\n';

    return {
      totals: {
        all: allActions.length,
        mkdir: mkdirActions.length,
        move: preAnchorMoves.length + regularMoves.length,
        trash: trashActions.length,
      },
      batches,
      fullText,
      changes,
      warnings,
    };
  }

  NS.compileSlipstreamScript = compileSlipstreamScript;
})(window);
