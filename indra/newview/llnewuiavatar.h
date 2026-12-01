// Shared native-UI avatar name state. Unknown non-friend presence is not
// presented as offline; the buddy tracker is the authoritative friend state.
#pragma once

#include "llcallingcard.h"
#include "rlvactions.h"
#include <string>
#include <cstdint>

namespace slnewui
{
// Cache misses queue the existing asynchronous lookup; never use stored usernames as placeholders.
std::string newuiAvatarName(const LLUUID& id);
std::string newuiAvatarSearch(const LLUUID& id);
std::string newuiAvatarSortName(const LLUUID& id);
uint64_t newuiAvatarNameRevision();

struct AvatarNameState
{
    bool friendFlag = false;
    bool offline = false;
};

inline bool avatarPresentationAllowed(const LLUUID& id)
{
    return id.notNull() && RlvActions::canShowName(RlvActions::SNC_DEFAULT, id);
}

inline AvatarNameState avatarNameState(const LLUUID& id, bool knownPresent = false)
{
    if (!avatarPresentationAllowed(id)) return {};
    if (const auto* relationship = LLAvatarTracker::instance().getBuddyInfo(id))
        return {true, !knownPresent && !relationship->isOnline()};
    return {};
}

struct AvatarProfile
{
    std::string pictureSource, caption, bio;
    bool ready = false;
};
std::string avatarPictureSource(const LLUUID& id, F32 area, bool allowRequest = true);
AvatarProfile avatarProfile(const LLUUID& id, F32 area);
void clearAvatarProfiles();
}
