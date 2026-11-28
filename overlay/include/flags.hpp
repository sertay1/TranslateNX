#pragma once
#include "tesla.hpp"
#include <cmath>
#include <string>

// 26x17 keskin piksel ülke bayrağı çizici (3:2 oranında, 0 KB harici asset, saf RGBA4444 çizim)
inline void drawCountryFlag(tsl::gfx::Renderer* r, const std::string& code, s32 x, s32 y, u8 a = 0xF) {
    constexpr s32 W = 26;
    constexpr s32 H = 17;

    auto C = [a](u8 cr, u8 cg, u8 cb) { return tsl::Color(cr, cg, cb, a); };

    const tsl::Color RED    = C(0xE, 0x1, 0x1);
    const tsl::Color DRED   = C(0xA, 0x1, 0x2);
    const tsl::Color WHITE  = C(0xF, 0xF, 0xF);
    const tsl::Color BLUE   = C(0x1, 0x4, 0xD);
    const tsl::Color NAVY   = C(0x0, 0x2, 0x8);
    const tsl::Color SKY    = C(0x3, 0xB, 0xF);
    const tsl::Color GREEN  = C(0x1, 0xA, 0x4);
    const tsl::Color DGREEN = C(0x0, 0x7, 0x2);
    const tsl::Color YELLOW = C(0xF, 0xD, 0x1);
    const tsl::Color ORANGE = C(0xF, 0x7, 0x1);
    const tsl::Color BLACK  = C(0x1, 0x1, 0x1);
    const tsl::Color GOLD   = C(0xF, 0xB, 0x1);

    auto h2 = [&](tsl::Color t, tsl::Color b) {
        r->drawRect(x, y, W, 8, t);
        r->drawRect(x, y + 8, W, 9, b);
    };
    auto h3 = [&](tsl::Color c1, tsl::Color c2, tsl::Color c3) {
        r->drawRect(x, y, W, 6, c1);
        r->drawRect(x, y + 6, W, 5, c2);
        r->drawRect(x, y + 11, W, 6, c3);
    };
    auto v3 = [&](tsl::Color c1, tsl::Color c2, tsl::Color c3) {
        r->drawRect(x, y, 9, H, c1);
        r->drawRect(x + 9, y, 8, H, c2);
        r->drawRect(x + 17, y, 9, H, c3);
    };
    auto nordic = [&](tsl::Color bg, tsl::Color cross, bool border = false, tsl::Color bcol = tsl::Color(0xF, 0xF, 0xF, 0xF)) {
        r->drawRect(x, y, W, H, bg);
        if (border) {
            r->drawRect(x + 6, y, 5, H, bcol);
            r->drawRect(x, y + 6, W, 5, bcol);
            r->drawRect(x + 7, y, 3, H, cross);
            r->drawRect(x, y + 7, W, 3, cross);
        } else {
            r->drawRect(x + 7, y, 3, H, cross);
            r->drawRect(x, y + 7, W, 3, cross);
        }
    };
    auto leftTri = [&](tsl::Color triCol) {
        for (s32 row = 0; row < H; ++row) {
            s32 dist = (row < H / 2) ? row : (H - 1 - row);
            s32 len = dist + 2;
            r->drawRect(x, y + row, len, 1, triCol);
        }
    };
    auto circle = [&](float cx, float cy, float rad, tsl::Color col) {
        const float r2 = rad * rad;
        s32 x0 = std::max<s32>(0, static_cast<s32>(std::floor(cx - rad)));
        s32 x1 = std::min<s32>(W - 1, static_cast<s32>(std::ceil(cx + rad)));
        s32 y0 = std::max<s32>(0, static_cast<s32>(std::floor(cy - rad)));
        s32 y1 = std::min<s32>(H - 1, static_cast<s32>(std::ceil(cy + rad)));
        for (s32 py = y0; py <= y1; ++py) {
            float dy = static_cast<float>(py) - cy;
            for (s32 px = x0; px <= x1; ++px) {
                float dx = static_cast<float>(px) - cx;
                if (dx * dx + dy * dy <= r2) {
                    r->drawRect(x + px, y + py, 1, 1, col);
                }
            }
        }
    };
    auto star = [&](s32 cx, s32 cy, tsl::Color col) {
        r->drawRect(cx - 1, cy - 1, 3, 3, col);
        r->drawRect(cx, cy - 2, 1, 5, col);
        r->drawRect(cx - 2, cy, 5, 1, col);
    };

    // ─── Türk Bayrağı (Gerçek 3:2 oranında pürüzsüz çember hilal + 5 köşeli yıldız!) ─
    if (code == "TR") {
        r->drawRect(x, y, W, H, RED);

        // Gerçek geometrik çember farkı ile zarif beyaz hilal
        constexpr float ox = 9.5f,  oy = 8.0f, orad2 = 4.9f * 4.9f;
        constexpr float ix = 11.4f,            irad2 = 3.9f * 3.9f;
        for (s32 py = 2; py <= 14; ++py) {
            float dy = static_cast<float>(py) - oy;
            for (s32 px = 4; px <= 15; ++px) {
                float dxo = static_cast<float>(px) - ox;
                float dxi = static_cast<float>(px) - ix;
                if ((dxo * dxo + dy * dy <= orad2) && (dxi * dxi + dy * dy > irad2)) {
                    r->drawRect(x + px, y + py, 1, 1, WHITE);
                }
            }
        }

        // Hilalin açık ağzına bakan keskin 5 köşeli yıldız (merkez: 17, 8)
        constexpr s32 sx = 17;
        constexpr s32 sy = 8;
        r->drawRect(x + sx - 2, y + sy,     1, 1, WHITE); // Sol uç (hilale bakan)
        r->drawRect(x + sx - 1, y + sy - 1, 3, 3, WHITE); // Çekirdek
        r->drawRect(x + sx,     y + sy - 2, 1, 1, WHITE); // Üst-sol kol
        r->drawRect(x + sx,     y + sy + 2, 1, 1, WHITE); // Alt-sol kol
        r->drawRect(x + sx + 2, y + sy - 2, 1, 1, WHITE); // Sağ-üst uç
        r->drawRect(x + sx + 2, y + sy + 2, 1, 1, WHITE); // Sağ-alt uç
        r->drawRect(x + sx + 1, y + sy - 1, 1, 3, WHITE); // Sağ köprü
        r->drawRect(x + sx + 2, y + sy,     1, 1, RED);   // Sağ iç çentik (5 köşe formu!)
    } else if (code == "EN") {
        // Birleşik Krallık (Union Jack — 26x17)
        r->drawRect(x, y, W, H, NAVY);
        for (s32 i = 0; i < H; ++i) {
            s32 px1 = x + (i * (W - 2)) / (H - 1);
            s32 px2 = x + W - 3 - (i * (W - 2)) / (H - 1);
            r->drawRect(px1, y + i, 3, 1, WHITE);
            r->drawRect(px2, y + i, 3, 1, WHITE);
            r->drawRect(px1 + 1, y + i, 1, 1, RED);
            r->drawRect(px2 + 1, y + i, 1, 1, RED);
        }
        r->drawRect(x + 10, y, 6, H, WHITE);
        r->drawRect(x, y + 5, W, 7, WHITE);
        r->drawRect(x + 11, y, 4, H, RED);
        r->drawRect(x, y + 6, W, 5, RED);
    } else if (code == "JA") {
        r->drawRect(x, y, W, H, WHITE);
        circle(12.5f, 8.0f, 4.5f, RED);
    } else if (code == "KO") {
        r->drawRect(x, y, W, H, WHITE);
        circle(12.5f, 8.0f, 3.8f, RED);
        r->drawRect(x + 9, y + 8, 8, 4, WHITE);
        for (s32 py = 8; py <= 12; ++py) {
            float dy = static_cast<float>(py) - 8.0f;
            for (s32 px = 8; px <= 17; ++px) {
                float dx = static_cast<float>(px) - 12.5f;
                if (dx * dx + dy * dy <= 3.8f * 3.8f) r->drawRect(x + px, y + py, 1, 1, BLUE);
            }
        }
        r->drawRect(x + 3, y + 3, 4, 2, BLACK);
        r->drawRect(x + 19, y + 3, 4, 2, BLACK);
        r->drawRect(x + 3, y + 12, 4, 2, BLACK);
        r->drawRect(x + 19, y + 12, 4, 2, BLACK);
    } else if (code == "ZH") {
        r->drawRect(x, y, W, H, RED);
        star(x + 6, y + 5, YELLOW);
        r->drawRect(x + 11, y + 2, 1, 1, YELLOW);
        r->drawRect(x + 12, y + 5, 1, 1, YELLOW);
        r->drawRect(x + 12, y + 8, 1, 1, YELLOW);
        r->drawRect(x + 11, y + 10, 1, 1, YELLOW);
    } else if (code == "DE") {
        h3(BLACK, RED, YELLOW);
    } else if (code == "FR") {
        v3(BLUE, WHITE, RED);
    } else if (code == "ES") {
        r->drawRect(x, y, W, 4, RED);
        r->drawRect(x, y + 4, W, 9, YELLOW);
        r->drawRect(x, y + 13, W, 4, RED);
        r->drawRect(x + 6, y + 6, 4, 5, DRED);
    } else if (code == "IT") {
        v3(GREEN, WHITE, RED);
    } else if (code == "PT") {
        r->drawRect(x, y, 10, H, DGREEN);
        r->drawRect(x + 10, y, 16, H, RED);
        circle(10.0f, 8.0f, 3.0f, YELLOW);
        r->drawRect(x + 9, y + 7, 2, 3, WHITE);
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
        r->drawRect(x, y, W, H, DGREEN);
        r->drawRect(x + 6, y + 6, 14, 2, WHITE);
        r->drawRect(x + 7, y + 11, 12, 1, WHITE);
    } else if (code == "EL") {
        for (s32 i = 0; i < 9; ++i)
            r->drawRect(x, y + (i * H) / 9, W, 2, (i % 2 == 0) ? BLUE : WHITE);
        r->drawRect(x, y, 11, 10, BLUE);
        r->drawRect(x + 4, y, 3, 10, WHITE);
        r->drawRect(x, y + 4, 11, 2, WHITE);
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
        circle(12.5f, 8.0f, 2.0f, NAVY);
    } else if (code == "UR" || code == "SD") {
        r->drawRect(x, y, 7, H, WHITE);
        r->drawRect(x + 7, y, 19, H, DGREEN);
        circle(16.0f, 8.0f, 3.6f, WHITE);
        circle(17.5f, 7.3f, 3.0f, DGREEN);
        r->drawRect(x + 18, y + 6, 2, 2, WHITE);
    } else if (code == "ID" || code == "JW" || code == "SU") {
        h2(RED, WHITE);
    } else if (code == "VI") {
        r->drawRect(x, y, W, H, RED);
        star(x + 13, y + 8, YELLOW);
    } else if (code == "TH") {
        r->drawRect(x, y, W, 3, RED);
        r->drawRect(x, y + 3, W, 2, WHITE);
        r->drawRect(x, y + 5, W, 7, NAVY);
        r->drawRect(x, y + 12, W, 2, WHITE);
        r->drawRect(x, y + 14, W, 3, RED);
    } else if (code == "AZ") {
        h3(SKY, RED, GREEN);
        r->drawRect(x + 11, y + 7, 4, 3, WHITE);
        r->drawRect(x + 13, y + 7, 2, 3, RED);
        r->drawRect(x + 15, y + 8, 1, 1, WHITE);
    } else if (code == "KK") {
        r->drawRect(x, y, W, H, SKY);
        circle(13.0f, 8.0f, 3.2f, YELLOW);
        r->drawRect(x + 2, y + 2, 2, 13, YELLOW);
    } else if (code == "UZ") {
        h3(SKY, WHITE, GREEN);
        r->drawRect(x, y + 5, W, 1, RED);
        r->drawRect(x, y + 11, W, 1, RED);
        r->drawRect(x + 3, y + 1, 3, 3, WHITE);
    } else if (code == "KY") {
        r->drawRect(x, y, W, H, RED);
        circle(12.5f, 8.0f, 3.5f, YELLOW);
    } else if (code == "TG") {
        h3(RED, WHITE, GREEN);
        r->drawRect(x + 11, y + 7, 4, 3, GOLD);
    } else if (code == "CS") {
        h2(WHITE, RED);
        leftTri(BLUE);
    } else if (code == "SK") {
        h3(WHITE, BLUE, RED);
        r->drawRect(x + 5, y + 5, 5, 6, RED);
        r->drawRect(x + 6, y + 6, 3, 4, WHITE);
    } else if (code == "SL") {
        h3(WHITE, BLUE, RED);
        r->drawRect(x + 5, y + 4, 4, 4, BLUE);
    } else if (code == "HR") {
        h3(RED, WHITE, BLUE);
        r->drawRect(x + 11, y + 6, 4, 5, RED);
        r->drawRect(x + 12, y + 7, 2, 3, WHITE);
    } else if (code == "SR") {
        h3(RED, BLUE, WHITE);
        r->drawRect(x + 6, y + 5, 4, 6, GOLD);
    } else if (code == "BS") {
        r->drawRect(x, y, W, H, BLUE);
        for (s32 row = 0; row < H; ++row) {
            s32 startX = x + 7 + (row * 11) / H;
            s32 w = (x + 19) - startX;
            if (w > 0) r->drawRect(startX, y + row, w, 1, YELLOW);
        }
    } else if (code == "BG") {
        h3(WHITE, GREEN, RED);
    } else if (code == "RO") {
        v3(BLUE, YELLOW, RED);
    } else if (code == "HU") {
        h3(RED, WHITE, GREEN);
    } else if (code == "ET") {
        h3(BLUE, BLACK, WHITE);
    } else if (code == "LV") {
        r->drawRect(x, y, W, 6, DRED);
        r->drawRect(x, y + 6, W, 5, WHITE);
        r->drawRect(x, y + 11, W, 6, DRED);
    } else if (code == "LT") {
        h3(YELLOW, GREEN, RED);
    } else if (code == "BE") {
        r->drawRect(x, y, W, 11, RED);
        r->drawRect(x, y + 11, W, 6, GREEN);
        r->drawRect(x, y, 5, H, WHITE);
        r->drawRect(x + 1, y + 2, 3, 13, RED);
    } else if (code == "HY") {
        h3(RED, BLUE, ORANGE);
    } else if (code == "KA") {
        r->drawRect(x, y, W, H, WHITE);
        r->drawRect(x + 11, y, 4, H, RED);
        r->drawRect(x, y + 6, W, 5, RED);
        r->drawRect(x + 4, y + 2, 2, 2, RED);
        r->drawRect(x + 20, y + 2, 2, 2, RED);
        r->drawRect(x + 4, y + 13, 2, 2, RED);
        r->drawRect(x + 20, y + 13, 2, 2, RED);
    } else if (code == "SQ") {
        r->drawRect(x, y, W, H, RED);
        r->drawRect(x + 10, y + 5, 6, 7, BLACK);
    } else if (code == "MK") {
        r->drawRect(x, y, W, H, RED);
        r->drawRect(x, y + 7, W, 3, YELLOW);
        r->drawRect(x + 12, y, 2, H, YELLOW);
        circle(12.5f, 8.0f, 3.2f, YELLOW);
    } else if (code == "FA") {
        h3(GREEN, WHITE, RED);
        r->drawRect(x + 12, y + 7, 2, 3, RED);
    } else if (code == "IW" || code == "YI") {
        r->drawRect(x, y, W, H, WHITE);
        r->drawRect(x, y + 2, W, 2, BLUE);
        r->drawRect(x, y + 13, W, 2, BLUE);
        r->drawRect(x + 10, y + 6, 6, 5, BLUE);
        r->drawRect(x + 11, y + 7, 4, 3, WHITE);
    } else if (code == "GA") {
        v3(GREEN, WHITE, ORANGE);
    } else if (code == "GD") {
        r->drawRect(x, y, W, H, BLUE);
        for (s32 i = 0; i < H; ++i) {
            r->drawRect(x + (i * (W - 3)) / (H - 1), y + i, 3, 1, WHITE);
            r->drawRect(x + W - 3 - (i * (W - 3)) / (H - 1), y + i, 3, 1, WHITE);
        }
    } else if (code == "CY") {
        h2(WHITE, GREEN);
        r->drawRect(x + 8, y + 5, 10, 7, RED);
    } else if (code == "CA") {
        for (s32 i = 0; i < 9; ++i)
            r->drawRect(x, y + (i * H) / 9, W, 2, (i % 2 == 0) ? YELLOW : RED);
    } else if (code == "EU") {
        r->drawRect(x, y, W, H, RED);
        for (s32 i = 0; i < H; ++i) {
            r->drawRect(x + (i * (W - 2)) / (H - 1), y + i, 2, 1, GREEN);
            r->drawRect(x + W - 2 - (i * (W - 2)) / (H - 1), y + i, 2, 1, GREEN);
        }
        r->drawRect(x + 12, y, 2, H, WHITE);
        r->drawRect(x, y + 7, W, 3, WHITE);
    } else if (code == "GL") {
        r->drawRect(x, y, W, H, WHITE);
        for (s32 i = 0; i < H; ++i)
            r->drawRect(x + (i * (W - 3)) / (H - 1), y + i, 3, 1, SKY);
    } else if (code == "CO") {
        r->drawRect(x, y, W, H, WHITE);
        r->drawRect(x + 10, y + 5, 6, 7, BLACK);
        r->drawRect(x + 10, y + 6, 6, 1, WHITE);
    } else if (code == "MT") {
        r->drawRect(x, y, 13, H, WHITE);
        r->drawRect(x + 13, y, 13, H, RED);
        r->drawRect(x + 3, y + 3, 3, 3, C(0xB, 0xB, 0xB));
    } else if (code == "TL" || code == "CEB") {
        h2(BLUE, RED);
        leftTri(WHITE);
        r->drawRect(x + 3, y + 7, 2, 3, YELLOW);
    } else if (code == "MS") {
        for (s32 i = 0; i < 9; ++i)
            r->drawRect(x, y + (i * H) / 9, W, 2, (i % 2 == 0) ? RED : WHITE);
        r->drawRect(x, y, 12, 9, NAVY);
        r->drawRect(x + 4, y + 3, 4, 4, YELLOW);
    } else if (code == "BN") {
        r->drawRect(x, y, W, H, DGREEN);
        circle(12.0f, 8.0f, 3.8f, RED);
    } else if (code == "KM") {
        r->drawRect(x, y, W, 4, BLUE);
        r->drawRect(x, y + 4, W, 9, RED);
        r->drawRect(x, y + 13, W, 4, BLUE);
        r->drawRect(x + 9, y + 6, 8, 5, WHITE);
    } else if (code == "LO" || code == "HMN") {
        r->drawRect(x, y, W, 4, RED);
        r->drawRect(x, y + 4, W, 9, NAVY);
        r->drawRect(x, y + 13, W, 4, RED);
        circle(12.5f, 8.0f, 3.2f, WHITE);
    } else if (code == "MY") {
        h3(YELLOW, GREEN, RED);
        star(x + 13, y + 8, WHITE);
    } else if (code == "MN") {
        v3(RED, BLUE, RED);
        r->drawRect(x + 3, y + 5, 3, 7, YELLOW);
    } else if (code == "NE") {
        r->drawRect(x, y, W, H, NAVY);
        r->drawRect(x + 2, y + 1, 12, 7, RED);
        r->drawRect(x + 2, y + 8, 14, 8, RED);
        r->drawRect(x + 5, y + 4, 3, 2, WHITE);
        r->drawRect(x + 5, y + 11, 3, 2, WHITE);
    } else if (code == "SI") {
        r->drawRect(x, y, W, H, GOLD);
        r->drawRect(x + 1, y + 1, 4, 15, GREEN);
        r->drawRect(x + 5, y + 1, 4, 15, ORANGE);
        r->drawRect(x + 10, y + 1, 15, 15, DRED);
        r->drawRect(x + 14, y + 6, 7, 5, GOLD);
    } else if (code == "PS") {
        v3(BLACK, RED, DGREEN);
        r->drawRect(x + 12, y + 6, 2, 5, WHITE);
    } else if (code == "AF" || code == "XH" || code == "ZU") {
        h2(RED, BLUE);
        r->drawRect(x, y + 6, W, 5, WHITE);
        r->drawRect(x, y + 7, W, 3, GREEN);
        leftTri(BLACK);
    } else if (code == "AM") {
        h3(GREEN, YELLOW, RED);
        circle(12.5f, 8.0f, 2.5f, BLUE);
    } else if (code == "HA" || code == "IG" || code == "YO") {
        v3(GREEN, WHITE, GREEN);
    } else if (code == "SO") {
        r->drawRect(x, y, W, H, SKY);
        star(x + 13, y + 8, WHITE);
    } else if (code == "SW") {
        r->drawRect(x, y, W, H, GREEN);
        for (s32 i = 0; i < H; ++i) {
            s32 diag = x + W - 1 - (i * W) / H;
            r->drawRect(diag - 2, y + i, 5, 1, YELLOW);
            r->drawRect(diag - 1, y + i, 3, 1, BLACK);
        }
    } else if (code == "MG") {
        r->drawRect(x, y, 9, H, WHITE);
        r->drawRect(x + 9, y, 17, 8, RED);
        r->drawRect(x + 9, y + 8, 17, 9, GREEN);
    } else if (code == "NY") {
        h3(BLACK, RED, GREEN);
        r->drawRect(x + 11, y + 3, 4, 2, RED);
    } else if (code == "ST") {
        h3(BLUE, WHITE, GREEN);
        r->drawRect(x + 12, y + 7, 2, 3, BLACK);
    } else if (code == "SN") {
        h3(GREEN, YELLOW, RED);
        leftTri(WHITE);
    } else if (code == "HT") {
        h2(BLUE, RED);
        r->drawRect(x + 11, y + 6, 4, 5, WHITE);
    } else if (code == "MI") {
        r->drawRect(x, y, W, H, NAVY);
        r->drawRect(x, y, 11, 8, RED);
        r->drawRect(x + 5, y, 1, 8, WHITE);
        r->drawRect(x, y + 4, 11, 1, WHITE);
        r->drawRect(x + 18, y + 4, 2, 2, RED);
        r->drawRect(x + 21, y + 7, 2, 2, RED);
        r->drawRect(x + 18, y + 12, 2, 2, RED);
    } else if (code == "HAW") {
        for (s32 i = 0; i < 9; ++i)
            r->drawRect(x, y + (i * H) / 9, W, 2, (i % 3 == 0) ? WHITE : ((i % 3 == 1) ? RED : BLUE));
        r->drawRect(x, y, 11, 8, NAVY);
        r->drawRect(x + 5, y, 2, 8, RED);
        r->drawRect(x, y + 3, 11, 2, RED);
    } else if (code == "SM") {
        r->drawRect(x, y, W, H, RED);
        r->drawRect(x, y, 12, 8, NAVY);
        r->drawRect(x + 5, y + 2, 2, 2, WHITE);
        r->drawRect(x + 3, y + 5, 1, 1, WHITE);
        r->drawRect(x + 8, y + 5, 1, 1, WHITE);
    } else if (code == "EO") {
        r->drawRect(x, y, W, H, GREEN);
        r->drawRect(x, y, 10, 8, WHITE);
        star(x + 5, y + 4, GREEN);
    } else if (code == "LA") {
        r->drawRect(x, y, 13, H, YELLOW);
        r->drawRect(x + 13, y, 13, H, WHITE);
        r->drawRect(x + 18, y + 6, 3, 5, GOLD);
    } else {
        r->drawRect(x, y, W, H, NAVY);
        circle(12.5f, 8.0f, 4.0f, SKY);
    }

    // İnce çerçeve
    r->drawEmptyRect(x, y, W, H, tsl::Color(0x9, 0xA, 0xB, (a > 4 ? a - 3 : a)));
}
