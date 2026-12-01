// #703 The stream's document (decision 6.6; boards 1, 2, 7a, 7b and 8: .stream, .ln, .who, .objl, .x):
// one document under the windows (its z-index), shown without focus (llnewuistream.cpp, model "stream"). The lines are the
// board's: 13 / 18 dp text, 3 x 8 dp in, corners 6, 2 dp apart, on the bar surface with the kit's blur
// (dropped while a line fades: the blur ignores opacity), at most 460 dp wide; a name semibold in the
// text colour (an object's and an emote's in its line's colour), the object icon before an object's
// name, "x N" after a folded burst. The grip (the panels' 24 x 3 dp pill) at the top line's top edge
// while pointed at; the pill counting new lines under the newest line, so nothing moves when it shows.
// Sizes in dp, colours the kit's tokens or the chat colour settings' (set per line).
#pragma once

namespace LLNewUIStreamDocs
{
inline constexpr const char* kStreamRml = R"rml(<rml><head><title>stream</title><style>
/* under every other document by its z-index, which RmlUi keeps when a click focuses a line (it pulls only a
   document whose z-index is auto); never focus: none, which would click nothing in it */
body { position: absolute; left: 0; top: 0; right: 0; bottom: 0; pointer-events: none; z-index: -1; }
#stream { position: absolute; left: 24dp; bottom: 48dp; width: 460dp; display: flex; flex-direction: column; align-items: flex-start;
          pointer-events: none; }
#stream.r { align-items: flex-end; }
.ln { position: relative; max-width: 460dp; margin-top: 2dp; padding: 3dp 8dp; line-height: 18dp; border-radius: $radius;
      background-color: $bar; pointer-events: auto; cursor: pointer; }
.glass .ln { backdrop-filter: $blur; }
.glass .ln.fade { backdrop-filter: none; } /* the blur ignores opacity: a fading line would be a solid blurred box */
.who { font-weight: $weightStrong; color: $text; cursor: pointer; }
.whoc { font-weight: $weightStrong; cursor: pointer; }
.oico { display: inline-block; vertical-align: middle; width: 12dp; height: 12dp; margin: -2dp 4dp 0 0;
        decorator: llimage(NewUI_Object_Icon solid); }
.x { display: inline-block; height: 16dp; line-height: 16dp; padding: 0 5dp; margin-left: 4dp; border-radius: 8dp;
     background-color: $chip; color: $muted; font-size: $fontCaption; vertical-align: 1dp; }
/* the grip: the panels' pill, 24 x 3 dp, centred on the top line's top edge (a 32 x 10 dp target) */
/* a message to you (decision 6.4): the IM's tint over the bar, its own hairline, the tag (a lock and "IM") before the name */
.ln.im { background-color: $imLine; border-width: 1dp; border-color: $imEdge; padding: 2dp 7dp; }
.imt { display: inline-block; height: 16dp; line-height: 16dp; padding: 0 5dp; margin-right: 6dp; border-radius: 8dp;
       background-color: $imTag; color: $imText; font-size: $fontCaption; font-weight: $weightStrong; vertical-align: 1dp; }
.ln.im .who { color: $imText; }
.lock { display: inline-block; vertical-align: middle; width: 10dp; height: 10dp; margin: -2dp 3dp 0 0;
        decorator: llimage(NewUI_Lock_Icon solid); image-color: $imText; }
#sgrip { position: absolute; left: 50%; top: -10dp; width: 32dp; height: 10dp; margin-left: -16dp; pointer-events: auto; cursor: move; }
#sgrip .bar { position: absolute; left: 4dp; top: 4dp; width: 24dp; height: 3dp; border-radius: 2dp; background-color: $muted; }
#sgrip:hover .bar { background-color: $text; }
/* the pill counting new lines: under the newest line, out of the column (nothing moves when it shows); a click
   on it is its line's (Nearby chat) */
#spill { position: absolute; left: 0; top: 100%; margin-top: 4dp; height: 20dp; line-height: 20dp; padding: 0 8dp; border-radius: 10dp;
         background-color: $raised; color: $text; font-size: $fontCaption; white-space: nowrap; pointer-events: auto; cursor: pointer; }
#stream.r #spill { left: auto; right: 0; }
.glass #spill { backdrop-filter: $blur; }
</style></head><body><div data-model="stream">
<div id="stream" role="log" aria-label="Nearby chat">
<div class="ln" data-for="l : lines" data-attr-line="it_index" data-class-fade="l.fading" data-style-opacity="l.alpha" data-style-color="l.color" data-class-im="l.im" data-event-click="open(it_index)"><div id="sgrip" data-if="l.first &amp;&amp; grip" data-attr-title="gripTip" data-event-mousedown="grip()" data-event-click="gripClick()"><div class="bar"></div></div><span class="oico" data-if="l.obj" data-style-image-color="l.color"></span><span class="imt" data-if="l.im"><span class="lock"></span>IM</span><span class="who" data-if="l.who != '' &amp;&amp; !l.tinted" data-event-click="who(it_index)">{{l.who}}</span><span class="whoc" data-if="l.who != '' &amp;&amp; l.tinted" data-event-click="who(it_index)">{{l.who}}</span>{{l.sep}}{{l.text}}<span class="x" data-if="l.fold != ''">{{l.fold}}</span><div id="spill" data-if="l.last &amp;&amp; pill != ''" data-event-click="openPill()">{{pill}}</div></div>
</div>
</div></body></rml>)rml";
} // namespace LLNewUIStreamDocs
