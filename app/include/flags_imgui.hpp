#pragma once
#include "imgui.h"
#include <cmath>
#include <string>

// 28x18 (3:2) vektörel ülke bayrağı çizici — 102 dilin tamamı için eksiksiz!
static inline void DrawFlagImGui(ImDrawList* dl, const std::string& code, ImVec2 p) {
    const float W = 28.0f, H = 18.0f;
    const ImU32 RED    = IM_COL32(227, 16, 28, 255);
    const ImU32 DRED   = IM_COL32(158, 20, 36, 255);
    const ImU32 WHITE  = IM_COL32(250, 250, 252, 255);
    const ImU32 BLUE   = IM_COL32(20, 78, 204, 255);
    const ImU32 NAVY   = IM_COL32(10, 38, 126, 255);
    const ImU32 SKY    = IM_COL32(55, 178, 242, 255);
    const ImU32 GREEN  = IM_COL32(20, 158, 68, 255);
    const ImU32 DGREEN = IM_COL32(10, 108, 44, 255);
    const ImU32 YELLOW = IM_COL32(252, 208, 22, 255);
    const ImU32 GOLD   = IM_COL32(246, 182, 24, 255);
    const ImU32 ORANGE = IM_COL32(246, 126, 22, 255);
    const ImU32 BLACK  = IM_COL32(20, 22, 26, 255);
    const ImU32 GRAY   = IM_COL32(182, 188, 196, 255);

    auto rect = [&](float rx, float ry, float rw, float rh, ImU32 col) {
        dl->AddRectFilled({p.x + rx, p.y + ry}, {p.x + rx + rw, p.y + ry + rh}, col);
    };
    auto h2 = [&](ImU32 t, ImU32 b) {
        rect(0, 0, W, H * 0.5f, t);
        rect(0, H * 0.5f, W, H * 0.5f, b);
    };
    auto h3 = [&](ImU32 c1, ImU32 c2, ImU32 c3) {
        rect(0, 0, W, 6.0f, c1);
        rect(0, 6.0f, W, 6.0f, c2);
        rect(0, 12.0f, W, 6.0f, c3);
    };
    auto v3 = [&](ImU32 c1, ImU32 c2, ImU32 c3) {
        rect(0, 0, 9.33f, H, c1);
        rect(9.33f, 0, 9.34f, H, c2);
        rect(18.67f, 0, 9.33f, H, c3);
    };
    auto nordic = [&](ImU32 bg, ImU32 cr, bool border = false, ImU32 bcol = IM_COL32(250, 250, 252, 255)) {
        rect(0, 0, W, H, bg);
        if (border) {
            rect(6.5f, 0, 5.5f, H, bcol);
            rect(0, 6.25f, W, 5.5f, bcol);
        }
        rect(7.75f, 0, 3.0f, H, cr);
        rect(0, 7.5f, W, 3.0f, cr);
    };
    auto leftTri = [&](ImU32 col) {
        dl->AddTriangleFilled(p, {p.x + 11.5f, p.y + H * 0.5f}, {p.x, p.y + H}, col);
    };
    auto star5 = [&](float cx, float cy, float r, ImU32 col) {
        ImVec2 pts[5];
        for (int i = 0; i < 5; ++i) {
            float ang = -3.1415926f * 0.5f + i * (2.0f * 3.1415926f / 5.0f);
            pts[i] = {p.x + cx + std::cos(ang) * r, p.y + cy + std::sin(ang) * r};
        }
        dl->AddTriangleFilled(pts[0], pts[2], pts[3], col);
        dl->AddTriangleFilled(pts[1], pts[3], pts[4], col);
        dl->AddTriangleFilled(pts[2], pts[4], pts[0], col);
    };
    auto saltire = [&](ImU32 col, float thick) {
        dl->AddLine(p, {p.x + W, p.y + H}, col, thick);
        dl->AddLine({p.x + W, p.y}, {p.x, p.y + H}, col, thick);
    };

    if (code == "TR") {
        rect(0, 0, W, H, RED);
        dl->AddCircleFilled({p.x + 10.5f, p.y + 9.0f}, 5.2f, WHITE, 20);
        dl->AddCircleFilled({p.x + 12.4f, p.y + 9.0f}, 4.1f, RED, 20);
        ImVec2 pts[5];
        float cx = p.x + 18.2f, cy = p.y + 9.0f, r = 2.7f;
        for (int i = 0; i < 5; ++i) {
            float ang = 3.1415926f + i * (2.0f * 3.1415926f / 5.0f);
            pts[i] = {cx + std::cos(ang) * r, cy + std::sin(ang) * r};
        }
        dl->AddTriangleFilled(pts[0], pts[2], pts[3], WHITE);
        dl->AddTriangleFilled(pts[1], pts[3], pts[4], WHITE);
        dl->AddTriangleFilled(pts[2], pts[4], pts[0], WHITE);
    } else if (code == "EN") {
        rect(0, 0, W, H, NAVY);
        saltire(WHITE, 3.0f);
        saltire(RED, 1.2f);
        rect(11.0f, 0, 6.0f, H, WHITE);
        rect(0, 6.0f, W, 6.0f, WHITE);
        rect(12.0f, 0, 4.0f, H, RED);
        rect(0, 7.0f, W, 4.0f, RED);
    } else if (code == "JA") {
        rect(0, 0, W, H, WHITE);
        dl->AddCircleFilled({p.x + W * 0.5f, p.y + H * 0.5f}, 4.8f, RED, 20);
    } else if (code == "KO") {
        rect(0, 0, W, H, WHITE);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 4.2f, RED, 16);
        rect(9.0f, 9.0f, 10.0f, 5.0f, WHITE);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.5f}, 3.6f, BLUE, 16);
        rect(10.0f, 5.0f, 8.0f, 4.0f, RED);
        rect(3.0f, 3.0f, 4.0f, 2.0f, BLACK);
        rect(21.0f, 3.0f, 4.0f, 2.0f, BLACK);
        rect(3.0f, 13.0f, 4.0f, 2.0f, BLACK);
        rect(21.0f, 13.0f, 4.0f, 2.0f, BLACK);
    } else if (code == "ZH") {
        rect(0, 0, W, H, RED);
        star5(6.5f, 5.5f, 2.8f, YELLOW);
        dl->AddCircleFilled({p.x + 11.5f, p.y + 2.8f}, 0.9f, YELLOW, 8);
        dl->AddCircleFilled({p.x + 13.0f, p.y + 5.2f}, 0.9f, YELLOW, 8);
        dl->AddCircleFilled({p.x + 13.0f, p.y + 8.0f}, 0.9f, YELLOW, 8);
        dl->AddCircleFilled({p.x + 11.5f, p.y + 10.2f}, 0.9f, YELLOW, 8);
    } else if (code == "DE") {
        h3(BLACK, RED, YELLOW);
    } else if (code == "FR") {
        v3(BLUE, WHITE, RED);
    } else if (code == "ES") {
        rect(0, 0, W, 4.2f, RED);
        rect(0, 4.2f, W, 9.6f, YELLOW);
        rect(0, 13.8f, W, 4.2f, RED);
        rect(6.5f, 6.5f, 4.0f, 5.0f, DRED);
    } else if (code == "IT") {
        v3(GREEN, WHITE, RED);
    } else if (code == "PT") {
        rect(0, 0, 11.0f, H, DGREEN);
        rect(11.0f, 0, W - 11.0f, H, RED);
        dl->AddCircleFilled({p.x + 11.0f, p.y + 9.0f}, 3.2f, YELLOW, 14);
        rect(10.0f, 7.5f, 2.0f, 3.0f, WHITE);
    } else if (code == "RU") {
        h3(WHITE, BLUE, RED);
    } else if (code == "UK") {
        h2(SKY, YELLOW);
    } else if (code == "PL") {
        h2(WHITE, RED);
    } else if (code == "NL" || code == "FY") {
        h3(RED, WHITE, BLUE);
    } else if (code == "LB") {
        h3(RED, WHITE, SKY);
    } else if (code == "AR") {
        rect(0, 0, W, H, DGREEN);
        rect(6.5f, 6.5f, 15.0f, 2.2f, WHITE);
        rect(8.0f, 11.2f, 12.0f, 1.4f, WHITE);
    } else if (code == "EL") {
        for (int i = 0; i < 9; ++i) rect(0, i * 2.0f, W, 2.0f, (i % 2 == 0) ? BLUE : WHITE);
        rect(0, 0, 12.0f, 10.0f, BLUE);
        rect(5.0f, 0, 2.2f, 10.0f, WHITE);
        rect(0, 4.0f, 12.0f, 2.2f, WHITE);
    } else if (code == "SV") {
        nordic(BLUE, YELLOW);
    } else if (code == "NO") {
        nordic(RED, NAVY, true, WHITE);
    } else if (code == "DA") {
        nordic(RED, WHITE);
    } else if (code == "FI") {
        nordic(WHITE, BLUE);
    } else if (code == "IS") {
        nordic(BLUE, RED, true, WHITE);
    } else if (code == "HI" || code == "GU" || code == "KN" || code == "ML" || code == "MR" || code == "PA" || code == "TA" || code == "TE") {
        h3(ORANGE, WHITE, GREEN);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 2.1f, NAVY, 12);
    } else if (code == "UR" || code == "SD") {
        rect(0, 0, 7.5f, H, WHITE);
        rect(7.5f, 0, W - 7.5f, H, DGREEN);
        dl->AddCircleFilled({p.x + 17.5f, p.y + 9.0f}, 4.0f, WHITE, 16);
        dl->AddCircleFilled({p.x + 19.2f, p.y + 8.1f}, 3.3f, DGREEN, 16);
        star5(20.5f, 7.2f, 1.6f, WHITE);
    } else if (code == "ID" || code == "JW" || code == "SU") {
        h2(RED, WHITE);
    } else if (code == "VI") {
        rect(0, 0, W, H, RED);
        star5(14.0f, 9.0f, 4.2f, YELLOW);
    } else if (code == "TH") {
        rect(0, 0, W, 3.0f, RED);
        rect(0, 3.0f, W, 2.5f, WHITE);
        rect(0, 5.5f, W, 7.0f, NAVY);
        rect(0, 12.5f, W, 2.5f, WHITE);
        rect(0, 15.0f, W, 3.0f, RED);
    } else if (code == "AZ") {
        h3(SKY, RED, GREEN);
        dl->AddCircleFilled({p.x + 13.5f, p.y + 9.0f}, 2.3f, WHITE, 12);
        dl->AddCircleFilled({p.x + 14.4f, p.y + 9.0f}, 1.8f, RED, 12);
        dl->AddCircleFilled({p.x + 16.4f, p.y + 9.0f}, 0.9f, WHITE, 8);
    } else if (code == "KK") {
        rect(0, 0, W, H, SKY);
        dl->AddCircleFilled({p.x + 14.5f, p.y + 9.0f}, 3.4f, YELLOW, 16);
        rect(2.5f, 2.0f, 2.2f, 14.0f, YELLOW);
    } else if (code == "UZ") {
        h3(SKY, WHITE, GREEN);
        rect(0, 5.5f, W, 1.0f, RED);
        rect(0, 11.5f, W, 1.0f, RED);
        dl->AddCircleFilled({p.x + 4.5f, p.y + 2.8f}, 1.6f, WHITE, 10);
        dl->AddCircleFilled({p.x + 5.2f, p.y + 2.8f}, 1.2f, SKY, 10);
    } else if (code == "KY") {
        rect(0, 0, W, H, RED);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 3.8f, YELLOW, 16);
    } else if (code == "TG") {
        h3(RED, WHITE, GREEN);
        rect(11.5f, 7.5f, 5.0f, 3.0f, GOLD);
    } else if (code == "CS") {
        h2(WHITE, RED);
        leftTri(BLUE);
    } else if (code == "SK") {
        h3(WHITE, BLUE, RED);
        rect(5.5f, 5.5f, 5.5f, 6.5f, RED);
        rect(7.5f, 6.5f, 1.5f, 4.5f, WHITE);
        rect(6.5f, 8.0f, 3.5f, 1.2f, WHITE);
    } else if (code == "SL") {
        h3(WHITE, BLUE, RED);
        rect(5.5f, 4.2f, 4.5f, 4.5f, BLUE);
    } else if (code == "HR") {
        h3(RED, WHITE, BLUE);
        rect(11.5f, 6.0f, 5.0f, 5.8f, RED);
        rect(12.8f, 7.2f, 2.4f, 3.2f, WHITE);
    } else if (code == "SR") {
        h3(RED, BLUE, WHITE);
        rect(6.5f, 5.5f, 4.5f, 6.5f, GOLD);
    } else if (code == "BS") {
        rect(0, 0, W, H, BLUE);
        dl->AddTriangleFilled({p.x + 7.5f, p.y}, {p.x + 21.0f, p.y}, {p.x + 21.0f, p.y + H}, YELLOW);
    } else if (code == "BG") {
        h3(WHITE, GREEN, RED);
    } else if (code == "RO") {
        v3(BLUE, YELLOW, RED);
    } else if (code == "HU") {
        h3(RED, WHITE, GREEN);
    } else if (code == "ET") {
        h3(BLUE, BLACK, WHITE);
    } else if (code == "LV") {
        rect(0, 0, W, 6.5f, DRED);
        rect(0, 6.5f, W, 5.0f, WHITE);
        rect(0, 11.5f, W, 6.5f, DRED);
    } else if (code == "LT") {
        h3(YELLOW, GREEN, RED);
    } else if (code == "BE") {
        rect(0, 0, W, 11.5f, RED);
        rect(0, 11.5f, W, 6.5f, GREEN);
        rect(0, 0, 5.5f, H, WHITE);
        rect(1.2f, 2.0f, 3.0f, 14.0f, RED);
    } else if (code == "HY") {
        h3(RED, BLUE, ORANGE);
    } else if (code == "KA") {
        rect(0, 0, W, H, WHITE);
        rect(12.0f, 0, 4.0f, H, RED);
        rect(0, 6.5f, W, 5.0f, RED);
        rect(4.5f, 2.2f, 2.2f, 2.2f, RED);
        rect(21.3f, 2.2f, 2.2f, 2.2f, RED);
        rect(4.5f, 13.5f, 2.2f, 2.2f, RED);
        rect(21.3f, 13.5f, 2.2f, 2.2f, RED);
    } else if (code == "SQ") {
        rect(0, 0, W, H, RED);
        rect(10.5f, 5.0f, 7.0f, 8.0f, BLACK);
    } else if (code == "MK") {
        rect(0, 0, W, H, RED);
        saltire(YELLOW, 2.0f);
        rect(0, 7.8f, W, 2.4f, YELLOW);
        rect(12.8f, 0, 2.4f, H, YELLOW);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 3.6f, YELLOW, 16);
    } else if (code == "FA") {
        h3(GREEN, WHITE, RED);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 1.8f, RED, 10);
    } else if (code == "IW" || code == "YI") {
        rect(0, 0, W, H, WHITE);
        rect(0, 2.2f, W, 2.2f, BLUE);
        rect(0, 13.6f, W, 2.2f, BLUE);
        dl->AddTriangle({p.x + 14.0f, p.y + 5.6f}, {p.x + 10.6f, p.y + 11.2f}, {p.x + 17.4f, p.y + 11.2f}, BLUE, 1.2f);
        dl->AddTriangle({p.x + 14.0f, p.y + 12.4f}, {p.x + 10.6f, p.y + 6.8f}, {p.x + 17.4f, p.y + 6.8f}, BLUE, 1.2f);
    } else if (code == "GA") {
        v3(GREEN, WHITE, ORANGE);
    } else if (code == "GD") {
        rect(0, 0, W, H, BLUE);
        saltire(WHITE, 3.0f);
    } else if (code == "CY") {
        h2(WHITE, GREEN);
        rect(8.5f, 5.2f, 11.0f, 7.6f, RED);
    } else if (code == "CA") {
        for (int i = 0; i < 9; ++i) rect(0, i * 2.0f, W, 2.0f, (i % 2 == 0) ? YELLOW : RED);
    } else if (code == "EU") {
        rect(0, 0, W, H, RED);
        saltire(GREEN, 2.6f);
        rect(12.5f, 0, 3.0f, H, WHITE);
        rect(0, 7.5f, W, 3.0f, WHITE);
    } else if (code == "GL") {
        rect(0, 0, W, H, WHITE);
        dl->AddLine(p, {p.x + W, p.y + H}, SKY, 3.5f);
    } else if (code == "CO") {
        rect(0, 0, W, H, WHITE);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 4.0f, BLACK, 16);
        rect(10.0f, 6.8f, 8.0f, 1.4f, WHITE);
    } else if (code == "MT") {
        rect(0, 0, 14.0f, H, WHITE);
        rect(14.0f, 0, 14.0f, H, RED);
        rect(3.0f, 3.0f, 3.2f, 3.2f, GRAY);
    } else if (code == "TL" || code == "CEB") {
        h2(BLUE, RED);
        leftTri(WHITE);
        dl->AddCircleFilled({p.x + 4.2f, p.y + 9.0f}, 1.8f, YELLOW, 10);
    } else if (code == "MS") {
        for (int i = 0; i < 9; ++i) rect(0, i * 2.0f, W, 2.0f, (i % 2 == 0) ? RED : WHITE);
        rect(0, 0, 13.0f, 9.5f, NAVY);
        dl->AddCircleFilled({p.x + 6.0f, p.y + 4.8f}, 2.3f, YELLOW, 12);
    } else if (code == "BN") {
        rect(0, 0, W, H, DGREEN);
        dl->AddCircleFilled({p.x + 12.8f, p.y + 9.0f}, 4.3f, RED, 16);
    } else if (code == "KM") {
        rect(0, 0, W, 4.2f, BLUE);
        rect(0, 4.2f, W, 9.6f, RED);
        rect(0, 13.8f, W, 4.2f, BLUE);
        rect(9.5f, 6.2f, 9.0f, 5.6f, WHITE);
    } else if (code == "LO" || code == "HMN") {
        rect(0, 0, W, 4.2f, RED);
        rect(0, 4.2f, W, 9.6f, NAVY);
        rect(0, 13.8f, W, 4.2f, RED);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 3.5f, WHITE, 16);
    } else if (code == "MY") {
        h3(YELLOW, GREEN, RED);
        star5(14.0f, 9.0f, 3.8f, WHITE);
    } else if (code == "MN") {
        v3(RED, BLUE, RED);
        rect(3.2f, 5.2f, 3.0f, 7.6f, YELLOW);
    } else if (code == "NE") {
        rect(0, 0, W, H, NAVY);
        dl->AddTriangleFilled({p.x + 2.0f, p.y + 1.0f}, {p.x + 16.0f, p.y + 8.5f}, {p.x + 2.0f, p.y + 8.5f}, RED);
        dl->AddTriangleFilled({p.x + 2.0f, p.y + 7.5f}, {p.x + 18.0f, p.y + 17.0f}, {p.x + 2.0f, p.y + 17.0f}, RED);
        dl->AddCircleFilled({p.x + 6.5f, p.y + 6.2f}, 1.3f, WHITE, 8);
        dl->AddCircleFilled({p.x + 6.5f, p.y + 13.0f}, 1.5f, WHITE, 8);
    } else if (code == "SI") {
        rect(0, 0, W, H, GOLD);
        rect(1.2f, 1.2f, 4.2f, 15.6f, GREEN);
        rect(5.4f, 1.2f, 4.2f, 15.6f, ORANGE);
        rect(10.8f, 1.2f, 16.0f, 15.6f, DRED);
        rect(15.0f, 6.2f, 7.5f, 5.5f, GOLD);
    } else if (code == "PS") {
        v3(BLACK, RED, DGREEN);
        rect(12.5f, 6.2f, 3.0f, 5.5f, WHITE);
    } else if (code == "AF" || code == "XH" || code == "ZU") {
        h2(RED, BLUE);
        rect(0, 6.2f, W, 5.6f, WHITE);
        rect(0, 7.4f, W, 3.2f, GREEN);
        leftTri(BLACK);
    } else if (code == "AM") {
        h3(GREEN, YELLOW, RED);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 2.7f, BLUE, 14);
    } else if (code == "HA" || code == "IG" || code == "YO") {
        v3(GREEN, WHITE, GREEN);
    } else if (code == "SO") {
        rect(0, 0, W, H, SKY);
        star5(14.0f, 9.0f, 3.8f, WHITE);
    } else if (code == "SW") {
        rect(0, 0, W, H, GREEN);
        dl->AddLine({p.x, p.y + H}, {p.x + W, p.y}, YELLOW, 5.2f);
        dl->AddLine({p.x, p.y + H}, {p.x + W, p.y}, BLACK, 3.0f);
    } else if (code == "MG") {
        rect(0, 0, 9.5f, H, WHITE);
        rect(9.5f, 0, W - 9.5f, 9.0f, RED);
        rect(9.5f, 9.0f, W - 9.5f, 9.0f, GREEN);
    } else if (code == "NY") {
        h3(BLACK, RED, GREEN);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 5.6f}, 2.4f, RED, 12);
    } else if (code == "ST") {
        h3(BLUE, WHITE, GREEN);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 2.0f, BLACK, 10);
    } else if (code == "SN") {
        h3(GREEN, YELLOW, RED);
        leftTri(WHITE);
    } else if (code == "HT") {
        h2(BLUE, RED);
        rect(11.5f, 6.2f, 5.0f, 5.6f, WHITE);
    } else if (code == "MI") {
        rect(0, 0, W, H, NAVY);
        rect(0, 0, 12.0f, 8.5f, RED);
        rect(5.2f, 0, 1.6f, 8.5f, WHITE);
        rect(0, 3.5f, 12.0f, 1.6f, WHITE);
        dl->AddCircleFilled({p.x + 20.0f, p.y + 4.5f}, 1.2f, RED, 8);
        dl->AddCircleFilled({p.x + 23.2f, p.y + 8.0f}, 1.2f, RED, 8);
        dl->AddCircleFilled({p.x + 20.0f, p.y + 13.0f}, 1.2f, RED, 8);
    } else if (code == "HAW") {
        for (int i = 0; i < 9; ++i) rect(0, i * 2.0f, W, 2.0f, (i % 3 == 0) ? WHITE : ((i % 3 == 1) ? RED : BLUE));
        rect(0, 0, 12.0f, 8.5f, NAVY);
        rect(5.0f, 0, 2.0f, 8.5f, RED);
        rect(0, 3.2f, 12.0f, 2.0f, RED);
    } else if (code == "SM") {
        rect(0, 0, W, H, RED);
        rect(0, 0, 13.0f, 8.5f, NAVY);
        dl->AddCircleFilled({p.x + 6.5f, p.y + 3.0f}, 1.1f, WHITE, 8);
        dl->AddCircleFilled({p.x + 4.2f, p.y + 5.8f}, 1.0f, WHITE, 8);
        dl->AddCircleFilled({p.x + 8.8f, p.y + 5.8f}, 1.0f, WHITE, 8);
    } else if (code == "EO") {
        rect(0, 0, W, H, GREEN);
        rect(0, 0, 10.5f, 8.5f, WHITE);
        star5(5.2f, 4.3f, 2.5f, GREEN);
    } else if (code == "LA") {
        rect(0, 0, 14.0f, H, YELLOW);
        rect(14.0f, 0, 14.0f, H, WHITE);
        rect(19.0f, 6.2f, 3.6f, 5.6f, GOLD);
    } else {
        rect(0, 0, W, H, NAVY);
        dl->AddCircleFilled({p.x + 14.0f, p.y + 9.0f}, 4.5f, SKY, 16);
    }

    dl->AddRect(p, {p.x + W, p.y + H}, IM_COL32(160, 185, 210, 160), 2.0f, 0, 1.0f);
}
