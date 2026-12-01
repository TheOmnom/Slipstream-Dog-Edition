// #703 The new interface's stream: nearby chat over the world for when the Chat panel is not showing it
// (decision 6.6; rules 2.6, 6.5, 7.9, 8.6, 8.8 and 9.6; boards 1, 2, 7a, 7b and 8). What it decides
// (the lines, their fade and fold, the pause in place, where it sits, the moved place) is slchatstream.h
// (slstream, host-tested, shared with camera mode's chat line); this controller feeds it and draws it
// (LLNewUIStreamDocs::kStreamRml, model "stream").
//
// Lines: what nearby chat holds (LLNearbyChatLog, camera mode's source too: what people and objects
// say, emotes, system lines), from when the stream started; nothing while a panel shows Nearby chat
// (rule 8.6), and what was said meanwhile stays in the panel. Names as the chat shows them: a hidden
// name stays hidden, an RLVa-filtered or @shownames name is the person's anonym (LLNewUIPerson::anonym)
// and no handle; friends are not marked (decision 7). Objects carry the object icon (rule 9.6), emotes
// the kit's green, colours the chat colour settings' (decision 6.7). While the stream runs the classic
// nearby overlay is off (LLViewerChat::isNearbyChatOverlayVisible) and a friend's online / offline toast
// is a system line in nearby chat instead ("Second Life: X is online", takePresence).
//
// Pointing at it holds it in place: nothing fades or comes in, a pill under the newest line counts the
// new lines, and the grip (the panels' 24 x 3 dp pill) shows at its top edge. A click on a line or the
// pill opens Nearby chat in the Chat panel; a click on a name opens the person card, a right-click on a
// person's line the person menu with Copy this line (rule 7.9), on an object's line its menu (Mute this
// object, rule 9.6). The grip drags it anywhere; it stays there (UINewStreamPlace, per account) and no
// longer follows the panel until "Follow the Chat panel" on the grip's right-click menu or "Reset the
// layout". Every press on it stays on it, and it never takes the keyboard (the document shows without
// focus; llnewui.cpp keepsKeyboard).
#pragma once

#include "llnotificationptr.h"
#include "lluuid.h"

#include <functional>

namespace Rml
{
class Context;
class Element;
class ElementDocument;
}

class LLNewUIStream
{
public:
    using DocumentLoader = std::function<Rml::ElementDocument*(const char* rml, const char* name)>;

    static LLNewUIStream& instance();
    bool start(Rml::Context* context, const DocumentLoader& load);
    void stop();
    bool active() const;
    bool reload(const DocumentLoader& load);
    bool ownsDocument(const Rml::ElementDocument* doc) const;
    // Each frame in play (llnewui.cpp, after the windows: it follows the Chat panel). True when the
    // document changed.
    bool sync();

    // Play goes away (camera mode, Video Studio: the RmlUi host hides the documents): what is said meanwhile
    // stays out of the stream (their own stream shows it); nothing else is lost.
    void away();
    // A right press on `hover` (`xDp`, `yDp` the pointer from the window's top left): true when it was on
    // the stream (the grip's menu, a person's menu, an object's, or nothing: it stays on the stream).
    bool rightPress(Rml::Element* hover, float xDp, float yDp);
    // The grip is held (llnewui.cpp keeps the mouse for the drag); the drag ends (the capture was lost).
    bool gripHeld() const;
    void endDrag();

    // The classic tip handler, before it logs or shows anything for `notification`: a friend's online /
    // offline notice is one system line in nearby chat while the stream runs ("Second Life: X is online"),
    // where the classic toast or its chat line would have shown. True when taken (nothing classic shows).
    static bool takePresence(const LLNotificationPtr& notification);
    // A message to you (an IM, conference or group line) where the classic interface would toast it
    // (its type's "new message action" is the pop-up; notify_of_message): one line in the stream, the
    // IM's tint, that fades as the others do (decision 6.4). Not while its conversation shows in a Chat
    // panel or play is away; it goes once its conversation shows. A click opens the conversation, the
    // name the person card, a right press the person menu. True when taken (no classic toast).
    static bool takeIM(const LLUUID& session, const LLUUID& from, const std::string& name, const std::string& text);
};

// The stream runs (the new interface is on and its RmlUi host is alive): the classic nearby overlay is off.
bool slNewUIStreamRuns();
// The friend a "Silicon Skies is online" / "... is offline" line the stream wrote names (by the line's
// text; null for any other line, or once the name is hidden): a system line carries no sender.
LLUUID slNewUIStreamPresencePerson(const std::string& text);
