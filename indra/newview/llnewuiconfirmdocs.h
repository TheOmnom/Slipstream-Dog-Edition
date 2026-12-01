// #703 The modal surface's document (llnewuiconfirm.cpp, model "confirm"): for a modal question a catcher
// over the whole window that holds the pointer; on it, centred, the kit's card, 400 dp wide: the title in
// the title weight (where there is one), the message (it keeps its lines; a long one scrolls inside, at most
// 300 dp), a link's address muted in a field with Copy at its end, a segmented choice, a text field, a list
// to pick a row from, then the foot: "Don't show again" or the dialog's toggle at the left, the buttons at
// the right, the default one last and filled with the accent. Colours, corners and heights are the kit's
// (.ncard, .nbtn, .field, .segmented, .toggle).
#pragma once

namespace LLNewUIConfirmDocs
{
inline constexpr const char* kConfirmRml = R"rml(<rml><head><title>confirm</title><style>
body { position: absolute; left: 0; top: 0; right: 0; bottom: 0; pointer-events: none; z-index: 10000; /* above every document */
       display: flex; flex-direction: column; align-items: center; justify-content: center; } /* the card centred both ways (rule 2.9) */
#catch { position: absolute; left: 0; top: 0; right: 0; bottom: 0; pointer-events: auto; cursor: default; }
#cfm { position: relative; width: 400dp; max-height: 90%; gap: 12dp; padding: 16dp 18dp; }
#cfm .ttl { display: block; font-size: $fontTitle; font-weight: $weightStrong; line-height: 20dp; color: $text; }
#cfm .q { display: block; line-height: 20dp; color: $text; }
#cfm .mtext { display: block; max-height: 300dp; overflow-y: auto; padding-right: 6dp; color: $text; }
#cfm .mtext p { display: block; line-height: 19dp; margin-bottom: 8dp; white-space: pre-wrap; word-break: break-word; }
#cfm .mtext p:last-child { margin-bottom: 0; }
#cfm .addr { display: flex; flex-direction: row; align-items: center; gap: 6dp; height: 30dp; padding: 0 4dp 0 10dp;
             box-sizing: border-box; border: 1dp $border; border-radius: $radiusControl; background-color: $field; }
#cfm .addr .u { flex: 1 1 0; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap;
                font-size: $fontCaption; color: $muted; }
#cfm .addr .nbtn { height: 22dp; line-height: 20dp; padding: 0 8dp; font-size: $fontCaption; }
#cfm .field { height: 28dp; line-height: 26dp; }
#cfm .cap { display: block; margin-bottom: -6dp; font-size: $fontCaption; line-height: 14dp; color: $muted; }
#cfm .clist { display: block; max-height: 168dp; overflow-y: auto; box-sizing: border-box; padding: 3dp; border: 1dp $border;
              border-radius: $radiusControl; background-color: $field; }
#cfm .crow { display: block; height: 24dp; line-height: 24dp; padding: 0 8dp; border-radius: $radiusSegment; white-space: nowrap;
             overflow: hidden; text-overflow: ellipsis; color: $text; cursor: pointer; }
#cfm .crow:hover { background-color: $hover; }
#cfm .crow.on { background-color: $selected; }
#cfm .foot { display: flex; flex-direction: row; align-items: center; gap: 8dp; margin-top: 4dp; }
#cfm .ign { display: flex; flex-direction: row; align-items: center; gap: 8dp; flex: 1 1 0; min-width: 0; cursor: pointer; }
#cfm .ign span { font-size: $fontCaption; color: $muted; }
#cfm .gap { flex: 1 1 0; }
#cfm .foot .nbtn { padding: 0 14dp; }
#cfm .foot .nbtn.off { opacity: 0.45; cursor: default; }
</style></head><body><div data-model="confirm">
<div id="catch" data-if="shown &amp;&amp; blocking" data-event-mousedown="catcher(true)" data-event-mouseup="catcher(false)"></div>
<div id="cfm" class="ncard" data-if="shown">
  <div class="ttl" data-if="title != ''">{{title}}</div>
  <div class="q" data-if="web &amp;&amp; !fromWeb">Open <span class="nwho">{{host}}</span> in your web browser?</div>
  <div class="q" data-if="web &amp;&amp; fromWeb">A web page wants to open <span class="nwho">{{host}}</span> in your web browser.</div>
  <div class="mtext" data-if="!web &amp;&amp; paras.size &gt; 0"><p data-for="p : paras">{{p}}</p></div>
  <div class="addr" data-if="web" data-attr-title="url"><span class="u">{{url}}</span><div class="nbtn" data-event-click="copy()">{{copyLabel}}</div></div>
  <div class="segmented" data-if="segments.size &gt; 0"><div class="seg" data-for="g : segments" data-class-on="it_index == segment" data-event-click="segmentPick(it_index)">{{g}}</div></div>
  <div class="field" data-if="fieldShown &amp;&amp; !password"><input id="mfield" class="bare" type="text" data-value="text" data-attr-maxlength="maxChars" data-attr-placeholder="placeholder"/></div>
  <div class="field" data-if="fieldShown &amp;&amp; password"><input id="mpass" class="bare" type="password" data-value="text" data-attr-maxlength="maxChars"/></div>
  <div class="cap" data-if="choicesShown &amp;&amp; choiceLabel != ''">{{choiceLabel}}</div>
  <div class="clist" data-if="choicesShown"><div class="crow" data-for="c : choices" data-class-on="it_index == choice" data-event-click="choicePick(it_index)">{{c}}</div></div>
  <div class="foot">
    <div class="ign" data-if="toggleShown" data-event-click="toggleFlip()"><div class="toggle" data-class-on="toggleOn"><div class="knob"></div></div><span>{{toggleLabel}}</span></div>
    <div class="gap" data-if="!toggleShown"></div>
    <div class="nbtn" data-for="b : buttons" data-class-accent="b.primary" data-class-off="b.off" data-event-click="answer(b.index)">{{b.label}}</div>
  </div>
</div>
</div></body></rml>)rml";
}
