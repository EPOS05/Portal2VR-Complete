// Draws every VR menu screen with the mod's real renderer. Built and run by make_screenshots.py.
// Writes <screen>.<mid|prev|side>.rgba files: a "width height" line, then raw RGBA.
#include "settings_panel.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
using P = menu::SettingsPanel;

struct Host : menu::SettingsHost
{
    std::map<std::string, double> v;
    double get(const std::string& k) override { return v[k]; }
    void set(const std::string& k, double x) override { v[k] = x; }
    void action(const std::string&) override {}
    int unlockedChapters() override { return 9; }
    std::vector<menu::SaveEntry> saves() override
    {
        std::vector<menu::SaveEntry> s;
        for (int i = 0; i < 9; ++i)
            s.push_back({ std::to_string(i), menu::saveTitle(i < 3 ? "sp_a2_intro" : "sp_a1_intro3"),
                          i == 1 ? "auto  21-12-2026  20:14" : "22-12-2026  19:02" });
        return s;
    }
};

static std::string dir;

static void write(const menu::Canvas& c, const std::string& name)
{
    FILE* f = std::fopen((dir + "/" + name + ".rgba").c_str(), "wb");
    if (!f) { std::perror("write"); std::exit(1); }
    std::fprintf(f, "%d %d\n", c.width(), c.height());
    std::fwrite(c.data(), 4, (size_t)c.width() * c.height(), f);
    std::fclose(f);
}

static void settle(P& p)
{
    for (int i = 0; i < 16; ++i) p.update();    // help panels are drawn over several updates
}

// The first hit belonging to a row, so it works for the main menu's list too.
static const P::Hit* rowHit(P& p, int row)
{
    for (const auto& h : p.hits())
        if (h.item == row && h.type != P::Hit::Tab) return &h;
    return nullptr;
}
static void point(P& p, int row)
{
    if (const auto* h = rowHit(p, row)) p.pointerMove(h->x + h->w / 2, h->y + h->h / 2);
    settle(p);
}
static void click(P& p, int row)
{
    point(p, row);
    p.pointerDown();
    p.pointerUp();
    p.pointerLeave();
    settle(p);
}

static void shot(P& p, const std::string& name, int hover = 0)
{
    p.pointerLeave();
    if (hover >= 0) point(p, hover);
    settle(p);
    menu::Canvas mid(P::kWidth, P::kHeight);
    p.compose(mid);
    write(mid, name + ".mid");
    if (p.hasPrevious()) write(p.layer(P::kLayerPrevious).canvas, name + ".prev");
    for (int i = 0; i <= P::kMaxRows; ++i)
        if (p.layer(P::kLayerHint0 + i).visible) { write(p.layer(P::kLayerHint0 + i).canvas, name + ".side"); break; }
}

static void settings(P& p, const std::string& prefix)
{
    const char* names[] = { "comfort", "controls", "weapon", "visuals", "game" };
    for (int i = 0; i < (int)p.pages().size() && i < 5; ++i)
    {
        p.setPage(i);
        shot(p, prefix + "-settings-" + std::to_string(i + 1) + "-" + names[i]);
    }
    p.setPage(0);
}

int main(int argc, char** argv)
{
    dir = argc > 1 ? argv[1] : ".";
    Host host;
    P p(&host);

    // show every option at its real default, then a few typical values for the game's own settings
    p.openSettings();
    settle(p);
    for (const auto& page : p.pages())
        for (const auto& item : page.items)
            if (!item.key.empty()) host.v[item.key] = item.def;
    host.v["GameVolume"] = 70;
    host.v["GameMusic"] = 50;
    p.invalidate();

    p.openMainMenu();  settle(p); shot(p, "main-menu");
    click(p, 1);       shot(p, "main-new-game");
    click(p, 6);       shot(p, "main-new-game-2");
    p.openMainMenu();  settle(p); click(p, 2); shot(p, "main-load-game");
    click(p, 6);       shot(p, "main-load-game-older");
    p.openMainMenu();  settle(p); click(p, 3); settings(p, "main");
    p.openMainMenu();  settle(p); click(p, 5); shot(p, "main-quit-confirm", -1);

    p.openPauseMenu(); settle(p); shot(p, "pause-menu");
    click(p, 2);       shot(p, "pause-load-game");
    click(p, 6);       shot(p, "pause-load-game-older");
    p.openPauseMenu(); settle(p); click(p, 4); settings(p, "pause");
    p.openPauseMenu(); settle(p); click(p, 6); shot(p, "pause-exit-confirm", -1);

    const char* buttons[] = { "A", "B", "X", "Right Trigger", "Left Trigger", "Right Grip", "Left Joystick" };
    menu::Canvas icons(7 * (P::kHintIcon + 16), P::kHintIcon + 16), icon(P::kHintIcon, P::kHintIcon);
    icons.clear(menu::rgb(0, 0, 0, 0));
    for (int i = 0; i < 7; ++i)
    {
        P::drawHintIcon(icon, buttons[i]);
        icons.blit(icon, 8 + i * (P::kHintIcon + 16), 8);
    }
    write(icons, "extra-hint-icons.mid");
    write(menu::paintScope(), "extra-zoom-screen.mid");
    menu::Canvas tab(P::kTabWidth, P::kTabHeight);
    P::drawTab(tab, false);
    write(tab, "extra-settings-tab.mid");
    return 0;
}
