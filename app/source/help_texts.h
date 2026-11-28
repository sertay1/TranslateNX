#pragma once
#include <cstdint>
#include <string>
#include <vector>

enum class HelpIcon {
    Memory,
    Hotkey,
    Live,
    Mode,
    Area,
    Api,
    Update
};

struct HelpCardData {
    HelpIcon                 icon;
    uint32_t                 accentCol; // IM_COL32(r,g,b,a)
    std::string              title;
    std::vector<std::string> bullets;
};

std::vector<HelpCardData> BuildHelpCards(const std::string& uiLang, const std::string& hotkeyLabel);
