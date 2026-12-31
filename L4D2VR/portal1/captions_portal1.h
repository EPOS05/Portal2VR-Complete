// Portal 1's subtitles. The game's HUD painting leaves a texture of ours empty, so the mod takes each caption's words
// as the game is about to show them (hooks_portal1.cpp) and draws them itself with the VR menus' text renderer, onto
// a panel in front of you (VR::ShowHudPanel). Nothing here needs Windows, so it can be tried on any machine.
#pragma once
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "../menu/canvas.h"

namespace p1cc
{
    constexpr int kWidth = 1280, kHeight = 400;     // the panel's picture
    constexpr float kText = 44.0f, kLine = 52.0f;   // letter size and line spacing, in its pixels
    constexpr float kMargin = 22.0f;
    constexpr int kMostLines = 6;
    constexpr float kLinger = 1.0f;                 // stays this long after the sound, as the game's cc_linger_time

    struct Caption
    {
        std::u32string text;            // one entry per character, '\n' where the game breaks the line
        menu::Color color;
        float wait = 0, left = 0;       // seconds until it appears, then until it goes
    };

    inline std::mutex mutex;
    inline std::deque<Caption> captions;
    inline bool changed = true;         // the picture no longer matches what should be on screen

    // The character at stream[i] as one code point; moves `i` on over the second half of a pair
    inline char32_t Character(const wchar_t *stream, size_t &i)
    {
        const char32_t c = static_cast<char32_t>(stream[i]);
        if (c >= 0xD800 && c <= 0xDBFF)
        {
            const char32_t low = static_cast<char32_t>(stream[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF)
            {
                ++i;
                return 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            }
        }
        return c == U'\t' || c == U'\r' || c == U'\n' ? U' ' : c;
    }

    // The mod's own font first. Characters it lacks come from the fonts Windows ships with, each read from disk only
    // when something first needs it: the Asian ones are large.
    class Fonts
    {
    public:
        Fonts(const unsigned char *data, unsigned size, const std::string &folder) : own_(data, size), folder_(folder) {}

        menu::Font &own() { return own_; }

        menu::Font &For(char32_t c)
        {
            if (own_.has(static_cast<int>(c)))
                return own_;
            const auto known = chosen_.find(c);
            if (known != chosen_.end())
                return *known->second;
            menu::Font *found = &own_;          // none has it: the font's own "missing" box
            // Segoe UI: Cyrillic, Greek and more. YaHei: Chinese and Japanese. Meiryo and MS Gothic: Japanese.
            // Malgun Gothic: Korean. Leelawadee: Thai.
            const char *const files[] = { "seguisb.ttf", "segoeui.ttf", "arial.ttf", "msyh.ttc", "msyh.ttf",
                "meiryo.ttc", "msgothic.ttc", "malgun.ttf", "leelawui.ttf", "tahoma.ttf" };
            for (const char *file : files)
            {
                const std::string name = file;
                const bool asian = name[0] == 'm';
                if (asian && !(c >= 0x1100))
                    continue;
                menu::Font *font = Load(name);
                if (font && font->has(static_cast<int>(c)))
                {
                    found = font;
                    break;
                }
            }
            chosen_[c] = found;
            return *found;
        }

    private:
        struct Loaded
        {
            std::vector<unsigned char> data;
            std::unique_ptr<menu::Font> font;       // reads from `data`
        };

        menu::Font *Load(const std::string &name)
        {
            const auto known = loaded_.find(name);
            if (known != loaded_.end())
                return known->second.font.get();
            Loaded &entry = loaded_[name];          // remembered even if missing, so it is tried once
            std::ifstream in(folder_ + name, std::ios::binary | std::ios::ate);
            const std::streamoff size = in ? static_cast<std::streamoff>(in.tellg()) : 0;
            if (size < 1024)
                return nullptr;
            entry.data.resize(static_cast<size_t>(size));
            in.seekg(0);
            if (!in.read(reinterpret_cast<char *>(entry.data.data()), size))
                return nullptr;
            entry.font = std::make_unique<menu::Font>(entry.data.data(), static_cast<unsigned>(entry.data.size()));
            return entry.font.get();
        }

        menu::Font own_;
        std::string folder_;
        std::map<std::string, Loaded> loaded_;
        std::map<char32_t, menu::Font *> chosen_;
    };

    inline float Width(Fonts &fonts, const std::u32string &text)
    {
        float width = 0;
        for (const char32_t c : text)
            width += fonts.For(c).advance(static_cast<int>(c), kText);
        return width;
    }

    // Chinese and Japanese are written without spaces, so a line may break before any of their characters, though not
    // before closing punctuation. Korean has spaces.
    inline bool BreaksBefore(char32_t c)
    {
        const bool closing = c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF0E || c == 0xFF01 || c == 0xFF1F
            || c == 0x300D || c == 0x300F || c == 0xFF09 || c == 0x30FC;
        return !closing && ((c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFF60)
            || (c >= 0x20000 && c <= 0x2FFFF));
    }

    // "255,128,0" at `from`; false if it is not three numbers
    inline bool ReadColor(const wchar_t *from, menu::Color &color)
    {
        int parts[3];
        for (int i = 0; i < 3; ++i)
        {
            wchar_t *end = nullptr;
            const long value = std::wcstol(from, &end, 10);
            if (end == from || (i < 2 && *end != L','))
                return false;
            parts[i] = static_cast<int>(value < 0 ? 0 : value > 255 ? 255 : value);
            from = end + 1;
        }
        color = menu::rgb(parts[0], parts[1], parts[2]);
        return true;
    }

    // Takes one caption as the game's files write it, tags and all. `soundEffects` false is the "Subtitles" setting:
    // speech only, so captions marked <sfx> are left out.
    inline void Add(const wchar_t *stream, float duration, bool fromPlayer, bool soundEffects)
    {
        if (!stream)
            return;
        std::vector<Caption> parts(1);
        parts[0].color = menu::rgb(255, 255, 255);
        float length = -1;
        for (size_t i = 0; stream[i] && i < 4096; ++i)
        {
            if (stream[i] != L'<')
            {
                parts.back().text += Character(stream, i);
                continue;
            }
            size_t end = i + 1;
            while (stream[end] && stream[end] != L'>')
                ++end;
            if (!stream[end])
                break;
            const std::wstring tag(stream + i + 1, stream + end);
            i = end;
            const size_t colon = tag.find(L':');
            std::wstring name = tag.substr(0, colon);
            for (wchar_t &c : name)
                c = static_cast<wchar_t>(std::towlower(c));
            const wchar_t *value = colon == std::wstring::npos ? L"" : tag.c_str() + colon + 1;
            if (name == L"sfx")
            {
                if (!soundEffects)
                    return;
            }
            else if (name == L"cr")
                parts.back().text += U'\n';
            else if (name == L"clr")
                ReadColor(value, parts.back().color);
            else if (name == L"playerclr")
            {
                // <playerclr:your colour:everyone else's>
                const wchar_t *other = std::wcschr(value, L':');
                ReadColor(fromPlayer || !other ? value : other + 1, parts.back().color);
            }
            else if (name == L"len")
                length = static_cast<float>(std::wcstod(value, nullptr));
            else if (name == L"delay")
            {
                // What follows appears that much later, in the same colour
                Caption next;
                next.color = parts.back().color;
                next.wait = parts.back().wait + static_cast<float>(std::wcstod(value, nullptr));
                parts.push_back(next);
            }
            // <b>, <i>, <norepeat> (the game has dealt with that one) and others change nothing here
        }

        const float whole = (length > 0 ? length : duration > 0 ? duration : 3.0f) + kLinger;
        const std::lock_guard<std::mutex> lock(mutex);
        for (Caption &part : parts)
        {
            if (part.text.find_first_not_of(U" \n") == std::u32string::npos)
                continue;
            part.left = (std::max)(whole - part.wait, 1.5f);
            captions.push_back(part);
            if (part.wait <= 0)
                changed = true;
        }
        while (captions.size() > 16)
            captions.pop_front();
    }

    inline void Clear()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (!captions.empty())
            changed = true;
        captions.clear();
    }

    // Moves time on. Not called while the game is paused.
    inline void Tick(float seconds)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        for (Caption &caption : captions)
        {
            if (caption.wait > 0)
            {
                caption.wait -= seconds;
                if (caption.wait <= 0)
                    changed = true;
            }
            else
            {
                caption.left -= seconds;
                if (caption.left <= 0)
                    changed = true;
            }
        }
        captions.erase(std::remove_if(captions.begin(), captions.end(),
            [](const Caption &c) { return c.wait <= 0 && c.left <= 0; }), captions.end());
    }

    // Splits at the game's line breaks, then so that each line fits the panel: between words where there are spaces
    inline std::vector<std::u32string> Wrap(Fonts &fonts, const std::u32string &text)
    {
        const float most = kWidth - 4 * kMargin;
        std::vector<std::u32string> lines;
        std::u32string line, word;
        bool space = false;             // whether a space came before `word`
        const auto endLine = [&]
        {
            if (!line.empty())
                lines.push_back(line);
            line.clear();
        };
        const auto endWord = [&]
        {
            if (word.empty())
                return;
            std::u32string longer = line.empty() ? word : line + (space ? U" " : U"") + word;
            if (!line.empty() && Width(fonts, longer) > most)
            {
                endLine();
                longer = word;
            }
            // A single word wider than the panel is cut
            while (longer.size() > 1 && Width(fonts, longer) > most)
            {
                size_t fits = longer.size() - 1;
                while (fits > 1 && Width(fonts, longer.substr(0, fits)) > most)
                    --fits;
                lines.push_back(longer.substr(0, fits));
                longer.erase(0, fits);
            }
            line = longer;
            word.clear();
            space = false;
        };
        for (const char32_t c : text)
        {
            if (c == U' ' || c == U'\n')
            {
                endWord();
                if (c == U'\n')
                    endLine();
                space = true;
                continue;
            }
            if (BreaksBefore(c))
                endWord();
            word += c;
        }
        endWord();
        endLine();
        return lines;
    }

    // Redraws the picture if it is out of date. Returns false if it was not; `shown` says whether it holds any text.
    inline bool Paint(menu::Canvas &canvas, Fonts &fonts, bool &shown)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (!changed)
            return false;
        changed = false;

        std::vector<std::pair<std::u32string, menu::Color>> lines;
        for (const Caption &caption : captions)
            if (caption.wait <= 0)
                for (const std::u32string &line : Wrap(fonts, caption.text))
                    lines.emplace_back(line, caption.color);
        if (static_cast<int>(lines.size()) > kMostLines)        // the newest stay
            lines.erase(lines.begin(), lines.end() - kMostLines);

        canvas.clear(menu::rgb(0, 0, 0, 0));
        shown = !lines.empty();
        if (!shown)
            return true;
        float widest = 0;
        for (const auto &line : lines)
            widest = (std::max)(widest, Width(fonts, line.first));
        // Lined up with the bottom of the picture, so the newest line is always in the same place
        const float wide = (std::min)(widest + 2 * kMargin, static_cast<float>(kWidth));
        const float tall = lines.size() * kLine + kMargin;
        const float left = (kWidth - wide) / 2, top = kHeight - tall;
        canvas.fillRoundRect(left, top, wide, tall, 14, menu::rgb(0, 0, 0, 165));
        float y = top + kMargin / 2 + kLine / 2;
        for (const auto &line : lines)
        {
            float x = (kWidth - Width(fonts, line.first)) / 2;
            const float baseline = y + fonts.own().capHeight(kText) / 2;
            for (const char32_t c : line.first)
            {
                menu::Font &font = fonts.For(c);
                canvas.letter(font, static_cast<int>(c), x, baseline, kText, line.second);
                x += font.advance(static_cast<int>(c), kText);
            }
            y += kLine;
        }
        return true;
    }
}
