// Launch options run before game selection, so they also work in an empty
// directory and never depend on a game's fonts, palette or renderer.
#ifndef __EMSCRIPTEN__
#include "nnblaunchhelp.h"
#include "baselayer.h"
#include "../../glue/nnbdefaults.h"

#include <algorithm>
#include <string>
#include <vector>

#if defined(RENDERTYPESDL) && SDL_TARGET == 2
# include "sdl_inc.h"
# if SDL_VERSION_ATLEAST(2, 0, 18)
#  define NNB_HELP_WINDOW
#  include "imgui.h"
#  include "imgui_internal.h"
#  include "imgui_impl_sdl2.h"
#  if defined EDUKE32_OSX
#   include "osxbits.h"
#  endif
#  if !defined(__APPLE__) && !defined(EDUKE32_TOUCH_DEVICES)
#   include "sdlappicon.h"
extern "C" struct sdlappicon sdlappicon;
#  endif
# endif
#endif

namespace
{
constexpr char docs[] = "https://nnb.nukemnet.com/reference/command-line.html";

enum Group { Start, Hosting, Network, Levels, Rules, Player, Video, Data, Demos, Editor,
             Games, BloodMatch, Debug, Files, Legacy, Managed, GroupCount };
char const *const groupLabels[] = {
    "Getting started", "Hosting", "Networking", "Levels", "Match rules", "Player & input",
    "Video & audio", "Game data", "Demos & streams", "Editor & scripts", "Game options",
    "Blood matches", "Diagnostics", "Files & paths", "Compatibility", "Managed options"
};
static_assert(ARRAY_SIZE(groupLabels) == GroupCount, "Each group needs a title");

enum Game { Duke = 1, SW = 2, Blood = 4, RR = 8, PS = 16, All = Duke | SW | Blood | RR | PS };
struct Family
{
    int mask;
    char const *label, *shortName, *keywords;
};
Family const families[] = {
    { All, "All games", "All games", "" },
    { Duke, "Duke family", "Duke", "Duke3D Duke Nukem 3D World Tour Ion Fury IonFury Aftershock NAM NAPALM WWII GI WW2GI" },
    { SW, "Shadow Warrior", "SW", "Shadow Warrior VoidSW" },
    { Blood, "Blood", "Blood", "Blood" },
    { RR, "Redneck Rampage", "RR", "Redneck Rampage" },
    { PS, "PowerSlave", "PS", "PowerSlave Exhumed" },
};

struct Option
{
    Group group;
    int games;
    char const *usage, *aliases, *description, *examples;
};

Option const options[] = {
#include "launchoptions.inc"
};

std::string gamesFor(int mask, bool compact = false)
{
    if (mask == All) return families[0].label;
    std::string result;
    for (auto const &family : families)
        if (family.mask != All && (mask & family.mask))
        {
            if (!result.empty()) result += ", ";
            result += compact ? family.shortName : family.label;
        }
    return result;
}

template <class Fn> void forExamples(Option const &option, Fn emit)
{
    char const *next = option.examples;
    for (int i = 0; next; ++i)
    {
        char const *end = Bstrchr(next, '\n');
        std::string const args = end ? std::string(next, end - next) : next;
        emit(i, "nnbuild " + args);
        next = end ? end + 1 : nullptr;
    }
}

void printHelp()
{
#ifdef _WIN32
    // A GUI executable can be launched from a terminal without std handles.
    // Preserve redirection and avoid allocating a new console for a short print.
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN && AttachConsole(ATTACH_PARENT_PROCESS))
        freopen("CONOUT$", "w", stdout);
#endif
    printf("NNBuild " NNB_VERSION "  |  Launch options\n"
           "Usage: nnbuild [files] [options]\n"
           "Use nnbuild -h for the interactive guide. Put -net last.\n"
           "Duke family includes Duke3D, World Tour, Ion Fury, NAM, NAPALM and WWII GI.\n"
           "PowerSlave also goes by Exhumed. Angle brackets mean required, square brackets optional.\n"
           "%s\n", docs);
    int prev = -1;
    for (auto const &option : options)
    {
        if (prev != option.group)
        {
            printf("\n[%s]\n", groupLabels[option.group]);
            prev = option.group;
        }
        printf("  %s%s%s  (%s)\n    %s\n", option.usage, *option.aliases ? ", " : "", option.aliases,
               gamesFor(option.games).c_str(), option.description);
        forExamples(option, [](int, std::string const &cmd) { printf("    $ %s\n", cmd.c_str()); });
    }
    fflush(stdout);
}

#ifdef NNB_HELP_WINDOW
// The help window uses SDL's software renderer. This keeps the guide usable
// even when the game cannot initialize OpenGL. The UI only draws textured
// triangles (a fixed font atlas and the application icon).
bool render(SDL_Renderer *renderer)
{
    ImDrawData const &draw = *ImGui::GetDrawData();
    if (draw.DisplaySize.x <= 0 || draw.DisplaySize.y <= 0) return true;
    SDL_RenderSetScale(renderer, draw.FramebufferScale.x, draw.FramebufferScale.y);
    SDL_SetRenderDrawColor(renderer, 16, 21, 29, 255);
    SDL_RenderClear(renderer);
    for (ImDrawList const *list : draw.CmdLists)
        for (auto const &cmd : list->CmdBuffer)
        {
            ImVec4 const clip = cmd.ClipRect;
            SDL_Rect rect = { (int)clip.x, (int)clip.y, (int)(clip.z - clip.x), (int)(clip.w - clip.y) };
            if (rect.w <= 0 || rect.h <= 0 || !cmd.ElemCount) continue;
            SDL_RenderSetClipRect(renderer, &rect);
            auto const *v = list->VtxBuffer.Data + cmd.VtxOffset;
            auto *texture = reinterpret_cast<SDL_Texture *>((uintptr_t)cmd.GetTexID());
            if (SDL_RenderGeometryRaw(renderer, texture, &v->pos.x, sizeof(*v),
                    reinterpret_cast<SDL_Color const *>(&v->col), sizeof(*v), &v->uv.x, sizeof(*v),
                    list->VtxBuffer.Size - (int)cmd.VtxOffset, list->IdxBuffer.Data + cmd.IdxOffset,
                    (int)cmd.ElemCount, sizeof(ImDrawIdx)) < 0)
                return false;
        }
    SDL_RenderSetClipRect(renderer, nullptr);
    SDL_RenderPresent(renderer);
    return true;
}

constexpr ImU32 accent = IM_COL32(92, 228, 200, 255);
constexpr ImU32 ink = IM_COL32(239, 244, 251, 255);
constexpr ImU32 muted = IM_COL32(160, 176, 197, 255);
constexpr ImU32 line = IM_COL32(46, 57, 72, 255);
constexpr ImU32 surface = IM_COL32(24, 31, 42, 255);
constexpr ImU32 field = IM_COL32(34, 44, 58, 255);

void styleGuide()
{
    auto &s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(24, 20);
    s.FramePadding = ImVec2(13, 9);
    s.ItemSpacing = ImVec2(10, 10);
    s.WindowRounding = 12;
    s.ChildRounding = s.FrameRounding = s.PopupRounding = 7;
    s.ScrollbarSize = 12;
    s.WindowBorderSize = 0;
    s.PopupBorderSize = 1;
    s.Colors[ImGuiCol_Text] = ImColor(ink);
    s.Colors[ImGuiCol_TextDisabled] = ImColor(muted);
    s.Colors[ImGuiCol_WindowBg] = ImColor(16, 21, 29);
    s.Colors[ImGuiCol_ChildBg] = s.Colors[ImGuiCol_PopupBg] = ImColor(surface);
    s.Colors[ImGuiCol_Border] = s.Colors[ImGuiCol_Separator] = ImColor(line);
    s.Colors[ImGuiCol_FrameBg] = s.Colors[ImGuiCol_Button] = ImColor(field);
    s.Colors[ImGuiCol_ButtonHovered] = s.Colors[ImGuiCol_FrameBgHovered] = ImColor(45, 59, 76);
    s.Colors[ImGuiCol_ButtonActive] = s.Colors[ImGuiCol_FrameBgActive] = ImColor(50, 67, 82);
    s.Colors[ImGuiCol_Header] = ImColor(31, 66, 70);
    s.Colors[ImGuiCol_HeaderHovered] = ImColor(38, 51, 67);
    s.Colors[ImGuiCol_HeaderActive] = ImColor(47, 66, 82);
    s.Colors[ImGuiCol_NavCursor] = ImColor(accent);
    s.Colors[ImGuiCol_ScrollbarBg] = ImColor(surface);
    s.Colors[ImGuiCol_ScrollbarGrab] = ImColor(65, 81, 102);
    s.Colors[ImGuiCol_ModalWindowDimBg] = ImColor(2, 6, 12, 202);
}

ImFont *loadFont(float size, bool bold = false, bool mono = false)
{
    ImFontConfig cfg;
    cfg.SizePixels = size;
    cfg.OversampleH = 2;
    auto *fonts = ImGui::GetIO().Fonts;
    std::string path;
#ifdef _WIN32
    char dir[MAX_PATH] = {};
    if (GetWindowsDirectoryA(dir, sizeof(dir)) < sizeof(dir))
        path = std::string(dir) + "\\Fonts\\" + (mono ? "consola.ttf" : bold ? "segoeuib.ttf" : "segoeui.ttf");
#elif defined __APPLE__
    path = std::string("/System/Library/Fonts/Supplemental/") +
        (mono ? "Courier New Bold.ttf" : bold ? "Arial Bold.ttf" : "Arial.ttf");
#else
    path = std::string("/usr/share/fonts/truetype/dejavu/DejaVuSans") +
        (mono ? "Mono.ttf" : bold ? "-Bold.ttf" : ".ttf");
#endif
    if (FILE *file = fopen(path.c_str(), "rb"))
    {
        fclose(file);
        if (auto *font = fonts->AddFontFromFileTTF(path.c_str(), size, &cfg)) return font;
    }
    return fonts->AddFontDefaultVector(&cfg);
}

std::string lower(std::string value)
{
    for (char &c : value)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

// Search each word, prioritizing primary names and aliases. Searching for
// --game should not return every example that uses --game as a qualifier.
int score(Option const &o, std::string const &query)
{
    if (query.empty()) return 0;
    std::string const usage = lower(o.usage);
    std::string const spellings = usage + " " + lower(o.aliases);
    std::string info = std::string(groupLabels[o.group]) + " " + o.description;
    for (auto const &f : families)
        if (o.games != All && (o.games & f.mask)) info += std::string(" ") + f.keywords;
    info = lower(info);
    int rank = 0;
    for (auto at = query.find_first_not_of(' '); at != std::string::npos; at = query.find_first_not_of(' ', at))
    {
        auto const end = query.find(' ', at);
        auto const part = query.substr(at, end - at);
        size_t const pos = spellings.find(part);
        if (pos == std::string::npos)
        {
            if (part[0] == '-' || part[0] == '/' || info.find(part) == std::string::npos) return -1;
            rank += 3;
        }
        else
        {
            // The first occurrence of "-v" in "--volume <number> -v" is
            // only a substring. Check each occurrence for a complete name
            // so Enter opens the alias before partial matches like --version.
            int best = 2;
            for (auto p = pos; p != std::string::npos; p = spellings.find(part, p + 1))
            {
                if (p && spellings[p-1] != ' ') continue;
                char const after = spellings[p + part.size()];
                if (after && after != ' ' && after != ',' && after != '<' && after != '[') continue;
                best = p ? 1 : 0;
                break;
            }
            rank += best;
        }
        if (end == std::string::npos) break;
        at = end;
    }
    return rank;
}

struct Guide
{
    ImFont *body = loadFont(18), *small = loadFont(16), *title = loadFont(27, true), *code = loadFont(18, false, true);
    SDL_Texture *logo = nullptr;
    int group = -1, family = 0, copied = -1;
    int counts[GroupCount] = {}, total = 0;
    Option const *selected = nullptr;
    char query[160] = {};
    bool focus = true, changed = true, linkFailed = false;
    std::vector<Option const *> shown;

    void filter();
    void categories(float width, float height);
    void rows(float height);
    void details();
    void documentation();
    bool frame();
};

void Guide::filter()
{
    shown.clear();
    std::fill_n(counts, GroupCount, 0);
    total = 0;
    std::string const search = lower(query);
    std::vector<std::pair<int, Option const *>> matches;
    for (auto const &o : options)
    {
        if (!(o.games & families[family].mask)) continue;
        int const rank = score(o, search);
        if (rank < 0) continue;
        ++counts[o.group];
        ++total;
        if (group < 0 || o.group == group)
            matches.emplace_back(rank, &o);
    }
    std::stable_sort(matches.begin(), matches.end(), [](auto const &a, auto const &b) { return a.first < b.first; });
    for (auto const &pair : matches) shown.push_back(pair.second);
}

void label(ImFont *font, ImU32 color, char const *text)
{
    ImGui::PushFont(font, font->LegacySize);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// Single-line previews only. The details sheet always shows the whole value.
void preview(ImFont *font, ImVec2 p, float width, ImU32 color, std::string value)
{
    float const size = font->LegacySize;
    if (font->CalcTextSizeA(size, FLT_MAX, 0, value.c_str()).x > width)
    {
        char const *end = nullptr;
        font->CalcTextSizeA(size, width - font->CalcTextSizeA(size, FLT_MAX, 0, "...").x, 0, value.c_str(), nullptr, &end);
        value.resize(end - value.c_str());
        value += "...";
    }
    ImGui::GetWindowDrawList()->AddText(font, size, p, color, value.c_str());
}
void Guide::categories(float width, float height)
{
    ImGui::BeginChild("Categories", ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    for (int i = -1; i < GroupCount; ++i)
    {
        int const count = i < 0 ? total : counts[i];
        if (!count && (family || *query) && i >= 0 && group != i) continue;
        ImGui::PushID(i);
        ImVec2 const p = ImGui::GetCursorScreenPos();
        auto *draw = ImGui::GetWindowDrawList();
        bool const active = i == group;
        if (ImGui::Selectable("##category", active, 0, ImVec2(0, 36)))
        {
            group = i;
            filter();
            changed = true;
        }
        float const right = p.x + ImGui::GetItemRectSize().x;
        if (active) draw->AddRectFilled({p.x, p.y+6}, {p.x+3, p.y+30}, accent, 1);
        draw->AddText(body, body->LegacySize, {p.x+14, p.y+9}, active ? accent : ink, i < 0 ? "All options" : groupLabels[i]);
        std::string const value = std::to_string(count);
        float const w = small->CalcTextSizeA(small->LegacySize, FLT_MAX, 0, value.c_str()).x;
        draw->AddText(small, small->LegacySize, {right-w-13, p.y+10}, active ? accent : muted, value.c_str());
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void Guide::rows(float height)
{
    if (changed)
    {
        ImGui::SetNextWindowScroll({0, 0});
        changed = false;
    }
    ImGui::BeginChild("Results", ImVec2(0, height), ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (shown.empty())
    {
        ImGui::SetCursorPos({22, 24});
        label(body, ink, "No matching options");
        ImGui::Indent(22);
        if (total)
        {
            label(small, muted, "There are matches in other categories.");
            if (ImGui::Button("Show all categories"))
            {
                group = -1;
                changed = true;
            }
        }
        else
        {
            label(small, muted, "Try a shorter search or clear the filters.");
            if (ImGui::Button("Clear filters"))
            {
                query[0] = 0;
                family = 0;
                group = -1;
                changed = focus = true;
            }
        }
        ImGui::Unindent(22);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGuiListClipper clipper;
    clipper.Begin((int)shown.size(), 65);
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
        {
            auto const &o = *shown[i];
            ImGui::PushID(i);
            ImVec2 const p = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##option", false, 0, {0, 65}))
                selected = &o;
            bool const hover = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            float const right = p.x + ImGui::GetItemRectSize().x;
            auto *draw = ImGui::GetWindowDrawList();
            std::string const scope = gamesFor(o.games, true);
            float const x = right - 35 - small->CalcTextSizeA(small->LegacySize, FLT_MAX, 0, scope.c_str()).x;
            draw->AddText(small, small->LegacySize, {x, p.y+12}, muted, scope.c_str());
            preview(code, {p.x+16, p.y+10}, x-p.x-22, accent, o.usage);
            std::string description = o.description;
            size_t const end = description.find(". ");
            if (end != std::string::npos) description.resize(end+1);
            preview(small, {p.x+16, p.y+36}, right-p.x-50, ink, description);
            draw->AddLine({p.x+16, p.y+64}, {right-12, p.y+64}, line);
            ImU32 const chevron = hover ? accent : muted;
            draw->AddLine({right-20, p.y+27}, {right-15, p.y+32}, chevron, 1.6f);
            draw->AddLine({right-15, p.y+32}, {right-20, p.y+37}, chevron, 1.6f);
            ImGui::PopID();
        }
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void Guide::documentation()
{
    if (ImGui::Button("Documentation   ", {178, 38}))
        linkFailed = SDL_OpenURL(docs) < 0;
    if (ImGui::IsItemHovered())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("Open in your default browser\n%s", docs);
    }
    ImVec2 const r = ImGui::GetItemRectMax();
    auto *draw = ImGui::GetWindowDrawList();
    draw->AddLine({r.x-20,r.y-15}, {r.x-12,r.y-23}, accent, 1.7f);
    draw->AddLine({r.x-19,r.y-23}, {r.x-12,r.y-23}, accent, 1.7f);
    draw->AddLine({r.x-12,r.y-23}, {r.x-12,r.y-16}, accent, 1.7f);
    if (linkFailed)
    {
        ImGui::TextWrapped("Browser unavailable. Open %s", docs);
        if (ImGui::SmallButton("Copy link")) linkFailed = SDL_SetClipboardText(docs) < 0;
    }
}

void Guide::details()
{
    if (!selected) return;

    constexpr char id[] = "Option details";
    bool const opening = !ImGui::IsPopupOpen(id);
    if (opening)
    {
        copied = -1;
        ImGui::OpenPopup(id);
        ImGui::SetNextWindowScroll({0, 0});
    }
    ImVec2 const screen = ImGui::GetIO().DisplaySize;
    float const width = (std::min)(screen.x-48, 710.f);
    ImGui::SetNextWindowPos({screen.x/2, screen.y/2}, ImGuiCond_Always, {.5f, .5f});
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, screen.y-48});
    ImGui::PushStyleColor(ImGuiCol_PopupBg, surface);
    if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove))
    {
        Option const &o = *selected;
        label(small, muted, groupLabels[o.group]);
        ImGui::SameLine();
        label(small, muted, " / ");
        ImGui::SameLine();
        label(small, muted, gamesFor(o.games).c_str());
        ImGui::PushTextWrapPos(0);
        label(code, accent, o.usage);
        if (*o.aliases) label(small, muted, (std::string("Also accepted   ") + o.aliases).c_str());
        ImGui::TextUnformatted(o.description);
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::Separator();
        label(small, muted, Bstrchr(o.examples, '\n') ? "EXAMPLES" : "EXAMPLE");
        forExamples(o, [&](int i, std::string const &cmd)
        {
            ImGui::PushID(i);
            float const right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            float const top = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(top+8);
            ImGui::PushTextWrapPos(right-100);
            label(code, ink, cmd.c_str());
            ImGui::PopTextWrapPos();
            ImGui::SameLine(right-86);
            ImGui::SetCursorPosY(top);
            if (ImGui::Button(copied == i ? "Copied" : "Copy", {86, 34}))
                copied = SDL_SetClipboardText(cmd.c_str()) == 0 ? i : -2;
            ImGui::PopID();
        });
        if (copied == -2) ImGui::TextUnformatted("Could not access the clipboard.");
        ImGui::Separator();
        documentation();
        ImGui::SameLine(ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-100);
        bool const close = ImGui::Button("Close", {100, 38});
        if (close || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            ImGui::CloseCurrentPopup();
            focus = true;
            selected = nullptr;
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
}

bool Guide::frame()
{
    auto const &io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("NNBuild", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize |
                                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    bool done = false;
    bool const popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    if (!popup && ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        if (*query)
        {
            query[0] = 0;
            changed = focus = true;
        }
        else done = true;
    }

    float const right = ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x;
    if (logo)
    {
        ImGui::Image((ImTextureID)(uintptr_t)logo, {48, 48});
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    label(title, ink, "Launch options");
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()-7);
    label(small, muted, "NNBuild   /   " NNB_VERSION);
    ImGui::EndGroup();
    ImGui::SameLine(right-178);
    documentation();

    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+6);
    float const filterWidth = 201;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {13, 12});
    if (focus && !popup)
    {
        ImGui::SetKeyboardFocusHere();
        focus = false;
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x-filterWidth-10-(*query ? 80 : 0));
    std::string const before = query;
    bool const enter = ImGui::InputTextWithHint("##find", "Search options, aliases and descriptions", query,
                                                sizeof(query), ImGuiInputTextFlags_EnterReturnsTrue |
                                                               ImGuiInputTextFlags_AutoSelectAll |
                                                               ImGuiInputTextFlags_EscapeClearsAll);
    if (before != query) changed = true;
    if (*query)
    {
        ImGui::SameLine();
        if (ImGui::Button("Clear", {70, 0}))
        {
            query[0] = 0;
            changed = focus = true;
        }
    }
    ImGui::SameLine(right-filterWidth);
    ImGui::SetNextItemWidth(filterWidth);
    if (ImGui::BeginCombo("##game", families[family].label))
    {
        for (int i = 0; i < (int)ARRAY_SIZE(families); ++i)
            if (ImGui::Selectable(families[i].label, i == family))
            {
                family = i;
                group = -1;
                changed = true;
            }
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();

    if (changed) filter();
    float const height = ImGui::GetContentRegionAvail().y - 31;
    categories(210, height);
    ImGui::SameLine();
    rows(height);
    if (enter && !shown.empty()) selected = shown.front();
    label(small, muted, (std::to_string(shown.size()) + (shown.size() == 1 ? " option" : " options")).c_str());
    char const *hint =
#ifdef __APPLE__
        "Cmd+F  Search      Enter  Details      Esc  Back";
#else
        "Ctrl+F  Search      Enter  Details      Esc  Back";
#endif
    float const w = small->CalcTextSizeA(small->LegacySize, FLT_MAX, 0, hint).x;
    ImGui::SameLine(right-w);
    label(small, muted, hint);
    details();
    ImGui::End();
    return !done;
}
bool runGuide(SDL_Window *window, SDL_Renderer *renderer)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    styleGuide();
    Guide guide;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    auto *atlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!atlas || SDL_UpdateTexture(atlas, nullptr, pixels, w * 4) < 0 ||
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND) < 0 ||
        !ImGui_ImplSDL2_InitForSDLRenderer(window, renderer))
    {
        SDL_DestroyTexture(atlas);
        ImGui::DestroyContext();
        return false;
    }
    io.Fonts->SetTexID((ImTextureID)(uintptr_t)atlas);
#if !defined(__APPLE__) && !defined(EDUKE32_TOUCH_DEVICES)
    if (auto *icon = SDL_CreateRGBSurfaceWithFormatFrom(sdlappicon.pixels, sdlappicon.width,
                              sdlappicon.height, 32, sdlappicon.width * 4, SDL_PIXELFORMAT_RGBA32))
    {
        SDL_SetWindowIcon(window, icon);
        guide.logo = SDL_CreateTextureFromSurface(renderer, icon);
        SDL_FreeSurface(icon);
    }
#endif
#ifdef EDUKE32_OSX
    osx_foreground();
#endif
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
    SDL_StartTextInput();
    bool ok = true, running = true;
    int redraw = 3;
    while (running)
    {
        SDL_Event event;
        // A few frames after an event allow keyboard focus and popups to
        // settle. While idle wake only for input or the blinking text caret.
        if (SDL_WaitEventTimeout(&event, redraw ? 12 : 200))
        {
            do
            {
                ImGui_ImplSDL2_ProcessEvent(&event);
                // Use the modifiers at key-down. A quick Ctrl+F can have
                // both modifiers released before the next UI frame.
#ifdef __APPLE__
                constexpr auto findKey = KMOD_GUI;
#else
                constexpr auto findKey = KMOD_CTRL;
#endif
                if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_f &&
                    (event.key.keysym.mod & findKey) && !guide.selected)
                    guide.focus = true;
                if (event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT &&
                    event.window.event == SDL_WINDOWEVENT_CLOSE))
                    running = false;
                if (event.type == SDL_DROPFILE || event.type == SDL_DROPTEXT)
                    SDL_free(event.drop.file);
            } while (SDL_PollEvent(&event));
            redraw = 3;
        }
        if (!running) break;
        if (redraw) --redraw;
        // ImGui spreads quick presses and releases over multiple frames.
        // Process the entire input batch before presenting or going idle,
        // including Enter immediately after typing a long option.
        for (;;)
        {
            ImGui_ImplSDL2_NewFrame();
            ImGui::NewFrame();
            running = guide.frame();
            if (!running || ImGui::GetCurrentContext()->InputEventsQueue.empty()) break;
            ImGui::EndFrame();
        }
        ImGui::Render();
        if (!(ok = render(renderer))) break;
    }
    SDL_StopTextInput();
    ImGui_ImplSDL2_Shutdown();
    SDL_DestroyTexture(guide.logo);
    SDL_DestroyTexture(atlas);
    ImGui::DestroyContext();
    return ok;
}

bool showWindow()
{
    if (g_forceHeadless || getenv("NNB_HIDE_WINDOW")) return false;
    char const *driver = getenv("SDL_VIDEODRIVER");
    if (driver && (!Bstrcasecmp(driver, "dummy") || !Bstrcasecmp(driver, "offscreen"))) return false;
#if defined __linux__
    if (!driver && !getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) return false;
#endif
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) return false;
    SDL_Rect bounds = {0, 0, 1100, 840};
    SDL_GetDisplayUsableBounds(0, &bounds);
    int const width = (std::min)(1040, bounds.w - 24);
    int const height = (std::min)(790, bounds.h - 56);
    auto *window = SDL_CreateWindow("NNBuild - Launch options", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                    width, height, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    bool ok = false;
    if (window)
    {
        SDL_SetWindowMinimumSize(window, (std::min)(width, 710), (std::min)(height, 440));
        if (auto *renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE))
        {
            ok = runGuide(window, renderer);
            SDL_DestroyRenderer(renderer);
        }
        SDL_DestroyWindow(window);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return ok;
}
#endif
} // namespace

void NNB_ShowLaunchHelp(NNBHelp mode)
{
#ifdef NNB_HELP_WINDOW
    if (mode == NNBHelp::Window && showWindow()) return;
#else
    (void)mode;
#endif
    printHelp();
}
#endif
