#pragma once

// User-initiated file import only. The engine parses data and never executes
// a dropped CFG. Each game supplies access to its own bindings and save code.
#include <string>
#include <vector>

struct nnb_profile_entry_t
{
    enum Type { Keys, AlternateKey, Bind, Unbound, MouseButton, JoyButton, JoyAxis,
                JoyDigital, JoyScale, JoyInvert, JoyDead, JoySaturate,
                MouseScale, Name, Preference };
    Type type;
    std::string action, value, second;
    int index = 0, side = 0;
};
using nnb_profile_t = std::vector<nnb_profile_entry_t>;
using nnb_apply_profile_t = int (*)(nnb_profile_t const &);
void NNB_SetProfileHandler(nnb_apply_profile_t apply);
void NNB_ImportsReady();
void NNB_PollImports();
void NNB_DropFile(char const *path);
void NNB_PickImport(bool skin);
char const *NNB_ImportLabel(bool skin);
char const *NNB_DropHint(bool skin);
bool NNB_StartInSettings();
bool NNB_ApplyPlayerSetting(char const *name, char const *value);
