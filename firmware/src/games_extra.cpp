#include "games.h"
#include "config.h"
#include <math.h>
#include <string.h>

// Shared Midnight Navy & Vibrant Arcade Palette
static constexpr uint16_t G_BG      = 0x0862; // #0A0C13
static constexpr uint16_t G_PANEL   = 0x10C4; // #151926
static constexpr uint16_t G_SEL     = 0x2148; // #222A44
static constexpr uint16_t G_LINE    = 0x2989; // #283048
static constexpr uint16_t G_ACC     = 0xFA27; // #FF453A
static constexpr uint16_t G_WHITE   = 0xF7DF; // #F6F8FC
static constexpr uint16_t G_SUB     = 0xCE9C; // #CDD3E2
static constexpr uint16_t G_DIM     = 0x8C95; // #8A93AA
static constexpr uint16_t G_GOLD    = 0xFE20; // #FFC400
static constexpr uint16_t G_GREEN   = 0x362B; // #34C759
static constexpr uint16_t G_BLUE    = 0x5D1F; // #5AA0FF
static constexpr uint16_t G_CYAN    = 0x4EBD; // #4CD6EC
static constexpr uint16_t G_PURPLE  = 0xA2DF; // #A45CFF
static constexpr uint16_t G_ORANGE  = 0xFCA4; // #FF9520
static constexpr uint16_t G_PINK    = 0xF996; // #FF3792
static constexpr uint16_t G_WOOD    = 0xB3A4; // #B47420

// ============================================================================
// GAME 5: BREAKOUT (Phá gạch — 60 FPS)
// ============================================================================
static const uint16_t BK_ROW_COLS[5] = {G_ACC, G_ORANGE, G_GOLD, G_GREEN, G_CYAN};

static void bkLoadLevel(MiniGames::BreakoutState& bk, uint8_t lvl) {
    for (int r = 0; r < MiniGames::BreakoutState::ROWS; ++r) {
        for (int c = 0; c < MiniGames::BreakoutState::COLS; ++c) {
            uint8_t hp = 1;
            if (lvl >= 2 && r == 0) hp = 2;
            if (lvl >= 3 && r == 1 && ((c + lvl) & 1)) hp = 2;
            bk.bricks[r][c] = hp;
        }
    }
    bk.padW = 58.0f;
    bk.padX = (TFT_WIDTH - bk.padW) * 0.5f;
    bk.padVx = 0.0f;
    bk.ballX = bk.padX + bk.padW * 0.5f;
    bk.ballY = 216.0f;
    for (int i = 0; i < 6; ++i) {
        bk.trailX[i] = bk.ballX;
        bk.trailY[i] = bk.ballY;
    }
    bk.trailHead = 0;
    bk.padFlashMs = 0;
    float spd = min(215.0f, 138.0f + (lvl - 1) * 16.0f);
    bk.vx = (random(0, 2) ? 0.55f : -0.55f) * spd;
    bk.vy = -0.84f * spd;
    bk.launched = false;
    bk.puActive = false;
    bk.combo = 0;
    bk.wideUntilMs = 0;
}

static void spawnFxBurst(MiniGames::FxDot* arr, int cap, int cnt, float x, float y, uint16_t col, uint8_t life, float spdMin, float spdMax) {
    for (int i = 0, s = 0; i < cap && s < cnt; ++i) {
        if (arr[i].life == 0) {
            float ang = (float)random(0, 628) * 0.01f;
            float spd = spdMin + (float)random(0, (int)(spdMax - spdMin));
            arr[i] = {x, y, cosf(ang) * spd, sinf(ang) * spd, col, life};
            s++;
        }
    }
}

void MiniGames::breakoutReset() {
    memset(&_ex.bk, 0, sizeof(_ex.bk));
    _score = 0;
    _paused = false;
    _gameOver = false;
    _ex.bk.lives = 3;
    _ex.bk.level = 1;
    bkLoadLevel(_ex.bk, 1);
    _ex.bk.lastMs = millis();
}

void MiniGames::breakoutInput(BtnEvent ev, bool isRepeat) {
    auto& bk = _ex.bk;
    if (isRepeat) return;
    if (ev == BtnEvent::OK) {
        if (_gameOver) {
            breakoutReset();
            breakoutDraw();
            if (_present) _present();
        } else if (!bk.launched) {
            bk.launched = true;
            bk.lastMs = millis();
        } else {
            _paused = !_paused;
            bk.lastMs = millis();
            breakoutDraw();
            if (_present) _present();
        }
        return;
    }
    if (_paused || _gameOver) return;
    if (ev == BtnEvent::LEFT) {
        if (fabsf(bk.padVx) < 90.0f) bk.padVx = -185.0f;
    } else if (ev == BtnEvent::RIGHT) {
        if (fabsf(bk.padVx) < 90.0f) bk.padVx = 185.0f;
    } else if (ev == BtnEvent::UP && !bk.launched) {
        bk.launched = true;
        bk.lastMs = millis();
    }
}

void MiniGames::breakoutTick(uint32_t now) {
    auto& bk = _ex.bk;
    if (_paused || _gameOver) return;
    if (now - bk.lastMs < 14) return;
    float dt = min(0.04f, (now - bk.lastMs) / 1000.0f);
    bk.lastMs = now;

    stepFx(bk.fx, 16, dt, 180.0f);

    // Powerup expiry
    if (bk.wideUntilMs != 0 && (int32_t)(now - bk.wideUntilMs) >= 0) {
        bk.wideUntilMs = 0;
        bk.padW = 58.0f;
        if (bk.padX + bk.padW > TFT_WIDTH - 4) bk.padX = TFT_WIDTH - 4 - bk.padW;
    }

    // Real-time continuous paddle physics from debounced heldMask()
    uint8_t held = Buttons::heldMask();
    int dir = ((held & BTN_HOLD_RIGHT) ? 1 : 0) - ((held & BTN_HOLD_LEFT) ? 1 : 0);
    if (dir != 0) {
        bk.padVx = constrain(bk.padVx + (float)dir * 2400.0f * dt, -295.0f, 295.0f);
    } else {
        float dec = 2600.0f * dt;
        if (fabsf(bk.padVx) <= dec) bk.padVx = 0.0f;
        else bk.padVx += (bk.padVx > 0.0f ? -dec : dec);
    }
    bk.padX += bk.padVx * dt;
    float maxPadX = (float)(TFT_WIDTH - 4) - bk.padW;
    if (bk.padX < 4.0f) { bk.padX = 4.0f; bk.padVx = 0.0f; }
    else if (bk.padX > maxPadX) { bk.padX = maxPadX; bk.padVx = 0.0f; }

    if (!bk.launched) {
        bk.ballX = bk.padX + bk.padW * 0.5f;
        bk.ballY = 216.0f;
        for (int i = 0; i < 6; ++i) { bk.trailX[i] = bk.ballX; bk.trailY[i] = bk.ballY; }
        breakoutDraw();
        if (_present) _present();
        return;
    }

    // Move falling powerup
    if (bk.puActive) {
        bk.puY += 85.0f * dt;
        if (bk.puY >= 216.0f && bk.puY <= 232.0f &&
            bk.puX >= bk.padX - 6.0f && bk.puX <= bk.padX + bk.padW + 6.0f) {
            bk.puActive = false;
            bk.padFlashMs = now;
            spawnFxBurst(bk.fx, 16, 6, bk.puX, 220.0f, G_GOLD, 16, 40.0f, 110.0f);
            if (bk.puType == 1) {
                bk.padW = 84.0f;
                bk.wideUntilMs = now + 10000UL;
                if (bk.padX + bk.padW > TFT_WIDTH - 4) bk.padX = TFT_WIDTH - 4 - bk.padW;
            } else {
                if (bk.lives < 5) bk.lives++;
                _score += 25;
            }
        } else if (bk.puY > TFT_HEIGHT + 8) {
            bk.puActive = false;
        }
    }

    // Record comet trail
    bk.trailHead = (bk.trailHead + 1) % 6;
    bk.trailX[bk.trailHead] = bk.ballX;
    bk.trailY[bk.trailHead] = bk.ballY;

    // Move ball
    float prevX = bk.ballX;
    float prevY = bk.ballY;
    bk.ballX += bk.vx * dt;
    bk.ballY += bk.vy * dt;

    constexpr float BALL_R = 4.0f;
    if (bk.ballX <= 4.0f + BALL_R) { bk.ballX = 4.0f + BALL_R; bk.vx = fabsf(bk.vx); }
    if (bk.ballX >= TFT_WIDTH - 4.0f - BALL_R) { bk.ballX = TFT_WIDTH - 4.0f - BALL_R; bk.vx = -fabsf(bk.vx); }
    if (bk.ballY <= 38.0f + BALL_R) { bk.ballY = 38.0f + BALL_R; bk.vy = fabsf(bk.vy); }

    // Paddle bounce
    if (bk.vy > 0 && bk.ballY >= 220.0f - BALL_R && prevY <= 225.0f &&
        bk.ballX >= bk.padX - BALL_R && bk.ballX <= bk.padX + bk.padW + BALL_R) {
        float hit = ((bk.ballX - bk.padX) / bk.padW) - 0.5f; // -0.5..+0.5
        float spd = sqrtf(bk.vx * bk.vx + bk.vy * bk.vy);
        float ang = hit * 2.15f; // Max ~62 deg bounce angle
        bk.vx = sinf(ang) * spd;
        bk.vy = -cosf(ang) * spd;
        if (fabsf(bk.vy) < spd * 0.35f) bk.vy = -spd * 0.35f;
        bk.ballY = 220.0f - BALL_R;
        bk.combo = 0;
        bk.padFlashMs = now;
        spawnFxBurst(bk.fx, 16, 4, bk.ballX, 220.0f, G_CYAN, 12, 30.0f, 80.0f);
    }

    // Brick collision
    const int bx0 = 7, by0 = 42, bw = 29, bh = 12, gap = 2;
    int alive = 0;
    bool bounced = false;
    for (int r = 0; r < BreakoutState::ROWS; ++r) {
        for (int c = 0; c < BreakoutState::COLS; ++c) {
            if (bk.bricks[r][c] == 0) continue;
            alive++;
            if (bounced) continue;
            int rx = bx0 + c * (bw + gap);
            int ry = by0 + r * (bh + gap);
            if (bk.ballX + BALL_R >= rx && bk.ballX - BALL_R <= rx + bw &&
                bk.ballY + BALL_R >= ry && bk.ballY - BALL_R <= ry + bh) {
                bk.bricks[r][c]--;
                if (bk.bricks[r][c] == 0) {
                    alive--;
                    bk.combo++;
                    _score += 10 + min<uint32_t>(20, bk.combo * 2);
                    spawnFxBurst(bk.fx, 16, 6, rx + bw * 0.5f, ry + bh * 0.5f, BK_ROW_COLS[r], 16, 45.0f, 120.0f);
                    if (!bk.puActive && random(0, 100) < 16) {
                        bk.puActive = true;
                        bk.puX = rx + bw * 0.5f;
                        bk.puY = ry + bh * 0.5f;
                        bk.puType = (random(0, 100) < 75) ? 1 : 2;
                    }
                } else {
                    _score += 5;
                    spawnFxBurst(bk.fx, 16, 3, rx + bw * 0.5f, ry + bh * 0.5f, G_WHITE, 10, 35.0f, 80.0f);
                }
                if (_score > getBestScore(GameId::BREAKOUT)) saveBestScore(GameId::BREAKOUT, _score);

                bool fromSide = (prevX + BALL_R < rx || prevX - BALL_R > rx + bw);
                if (fromSide) bk.vx = -bk.vx;
                else          bk.vy = -bk.vy;
                bounced = true;
            }
        }
    }

    if (alive == 0) {
        _score += 100;
        if (_score > getBestScore(GameId::BREAKOUT)) saveBestScore(GameId::BREAKOUT, _score);
        if (bk.level < 12) bk.level++;
        bkLoadLevel(bk, bk.level);
    } else if (bk.ballY > TFT_HEIGHT + 8) {
        if (bk.lives > 1) {
            bk.lives--;
            bk.launched = false;
            bk.puActive = false;
            bk.padX = (TFT_WIDTH - bk.padW) * 0.5f;
            bk.padVx = 0.0f;
            bk.ballX = bk.padX + bk.padW * 0.5f;
            bk.ballY = 216.0f;
            for (int i = 0; i < 6; ++i) { bk.trailX[i] = bk.ballX; bk.trailY[i] = bk.ballY; }
            bk.vy = -fabsf(bk.vy);
        } else {
            bk.lives = 0;
            _gameOver = true;
            saveBestScore(GameId::BREAKOUT, _score);
        }
    }

    breakoutDraw();
    if (_present) _present();
}

void MiniGames::breakoutDraw() {
    const auto& bk = _ex.bk;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Phá gạch", _score, getBestScore(GameId::BREAKOUT));

    // Sub info bar + court rim
    _g->setFont(_fontSm);
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(G_CYAN, G_BG);
    char lv[16];
    snprintf(lv, sizeof(lv), "Màn %u", (unsigned)bk.level);
    _g->drawString(lv, 8, 32);

    for (int i = 0; i < (int)bk.lives; ++i) {
        _g->fillCircle(TFT_WIDTH - 12 - i * 11, 32, 4, G_ACC);
        _g->drawPixel(TFT_WIDTH - 13 - i * 11, 30, G_WHITE);
    }
    _g->drawRect(2, 38, TFT_WIDTH - 4, TFT_HEIGHT - 40, G_LINE);

    // 3D Beveled Bricks (armored & cracked indicators)
    const int bx0 = 7, by0 = 42, bw = 29, bh = 12, gap = 2;
    for (int r = 0; r < BreakoutState::ROWS; ++r) {
        for (int c = 0; c < BreakoutState::COLS; ++c) {
            uint8_t hp = bk.bricks[r][c];
            if (hp == 0) continue;
            int x = bx0 + c * (bw + gap);
            int y = by0 + r * (bh + gap);
            uint16_t col = BK_ROW_COLS[r];
            drawBevelRect(_g, x, y, bw, bh, col, 3);
            bool startedArmored = (bk.level >= 2 && r == 0) || (bk.level >= 3 && r == 1 && ((c + bk.level) & 1));
            if (hp > 1) {
                _g->drawRoundRect(x, y, bw, bh, 3, G_WHITE);
                _g->drawFastHLine(x + 4, y + 3, bw - 8, G_WHITE);
            } else if (startedArmored) {
                _g->drawLine(x + 8, y + 2, x + 13, y + 7, G_BG);
                _g->drawLine(x + 13, y + 7, x + 18, y + 10, G_BG);
            }
        }
    }

    // Brick shatter particles
    for (int i = 0; i < 16; ++i) {
        if (bk.fx[i].life > 0) {
            _g->fillRect((int)bk.fx[i].x - 1, (int)bk.fx[i].y - 1, 3, 3, bk.fx[i].col);
        }
    }

    // Falling powerup with pulsing halo
    if (bk.puActive) {
        uint16_t pc = (bk.puType == 1) ? G_CYAN : G_ACC;
        if ((now / 140) & 1) _g->drawRoundRect((int)bk.puX - 11, (int)bk.puY - 7, 22, 14, 6, G_WHITE);
        drawBevelRect(_g, (int)bk.puX - 9, (int)bk.puY - 5, 18, 10, pc, 4);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(G_BG, pc);
        _g->drawString((bk.puType == 1) ? "W" : "+", (int)bk.puX, (int)bk.puY);
    }

    // Paddle with hit flash & cyan end-caps
    int px = (int)roundf(bk.padX);
    int pw = (int)roundf(bk.padW);
    bool flash = (bk.padFlashMs != 0 && (now - bk.padFlashMs) < 90);
    uint16_t pcol = flash ? G_WHITE : ((bk.wideUntilMs != 0) ? G_CYAN : G_BLUE);
    drawBevelRect(_g, px, 221, pw, 9, pcol, 4);
    _g->fillRoundRect(px, 221, 7, 9, 4, G_CYAN);
    _g->fillRoundRect(px + pw - 7, 221, 7, 9, 4, G_CYAN);

    // Ball comet trail + bright glossy ball
    if (bk.launched) {
        for (int i = 1; i <= 5; ++i) {
            int idx = (bk.trailHead + i) % 6;
            uint16_t tc = blend565(G_BG, G_CYAN, (uint8_t)(i * 38));
            _g->fillCircle((int)roundf(bk.trailX[idx]), (int)roundf(bk.trailY[idx]), max(1, (i + 1) / 2), tc);
        }
    }
    int bx = (int)roundf(bk.ballX), by = (int)roundf(bk.ballY);
    _g->drawCircle(bx, by, 5, blend565(G_BG, G_CYAN, 110));
    _g->fillCircle(bx, by, 4, G_WHITE);

    if (!bk.launched && !_gameOver && !_paused) {
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(G_SUB, G_BG);
        _g->drawString("Trái/Phải đỡ · OK phóng bóng", TFT_WIDTH / 2, 178);
    } else if (_paused) {
        drawOverlayBox("Tạm dừng", "OK: Tiếp tục", "Back: Thoát");
    } else if (_gameOver) {
        char sc[32];
        snprintf(sc, sizeof(sc), "Điểm: %lu", (unsigned long)_score);
        drawOverlayBox("Hết mạng!", sc, "OK: Chơi lại · Back: Thoát");
    }
}

// ============================================================================
// GAME 6: DINO RUN (Khủng long chạy — 60 FPS ngày/đêm)
// ============================================================================
static constexpr float DN_GROUND_Y = 204.0f;

void MiniGames::dinoReset() {
    memset(&_ex.dn, 0, sizeof(_ex.dn));
    _score = 0;
    _paused = false;
    _gameOver = false;
    auto& dn = _ex.dn;
    dn.dinoY = DN_GROUND_Y;
    dn.vy = 0.0f;
    dn.speed = 165.0f;
    dn.dist = 0.0f;
    dn.ducking = false;
    dn.spawnInMs = 900;
    for (int i = 0; i < 3; ++i) {
        dn.cloudX[i] = 40.0f + i * 110.0f;
        dn.cloudY[i] = 52 + (i % 2) * 24;
    }
    uint32_t now = millis();
    dn.lastLegMs = now;
    dn.lastMs = now;
}

void MiniGames::dinoInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    auto& dn = _ex.dn;
    if (ev == BtnEvent::OK) {
        if (_gameOver) {
            dinoReset();
            dinoDraw();
            if (_present) _present();
            return;
        }
        if (dn.dinoY >= DN_GROUND_Y - 1.5f) {
            dn.vy = -345.0f;
            dn.ducking = false;
        }
        return;
    }
    if (_gameOver) return;
    if (ev == BtnEvent::UP) {
        if (dn.dinoY >= DN_GROUND_Y - 1.5f) {
            dn.vy = -345.0f;
            dn.ducking = false;
        }
    } else if (ev == BtnEvent::DOWN) {
        if (dn.dinoY < DN_GROUND_Y - 1.5f) {
            dn.vy = max(dn.vy, 380.0f);
        } else {
            dn.ducking = true;
        }
    } else if (ev == BtnEvent::RIGHT) {
        _paused = !_paused;
        dn.lastMs = millis();
        dinoDraw();
        if (_present) _present();
    }
}

void MiniGames::dinoTick(uint32_t now) {
    auto& dn = _ex.dn;
    if (_paused || _gameOver) return;
    if (now - dn.lastMs < 14) return;
    uint32_t dtMs = now - dn.lastMs;
    float dt = min(0.04f, dtMs / 1000.0f);
    dn.lastMs = now;

    // Real-time continuous jump / duck / fast-fall from debounced heldMask()
    uint8_t held = Buttons::heldMask();
    bool holdDown = (held & BTN_HOLD_DOWN) != 0;
    bool holdJump = (held & (BTN_HOLD_UP | BTN_HOLD_OK)) != 0;
    if (holdDown) {
        if (dn.dinoY < DN_GROUND_Y - 1.5f) {
            dn.vy = max(dn.vy, 380.0f);
            dn.ducking = false;
        } else {
            dn.ducking = true;
        }
    } else {
        dn.ducking = false;
        if (holdJump && dn.dinoY >= DN_GROUND_Y - 1.5f) {
            dn.vy = -345.0f;
        }
    }

    // Smooth day <-> night interpolation every 300 points
    float targetNight = (((_score / 300) & 1) != 0) ? 1.0f : 0.0f;
    dn.nightMix += (targetNight - dn.nightMix) * min(1.0f, dt * 1.8f);
    stepFx(dn.fx, 10, dt, 180.0f);

    if (now - dn.lastLegMs >= 95) {
        dn.lastLegMs = now;
        dn.legFrame ^= 1;
        if (dn.dinoY >= DN_GROUND_Y - 1.0f) {
            spawnFxBurst(dn.fx, 10, 1, 43.0f, DN_GROUND_Y - 1.0f, G_DIM, 10, 18.0f, 45.0f);
        }
    }

    dn.speed = min(330.0f, 165.0f + (_score * 0.22f));
    dn.dist += dn.speed * dt;
    uint32_t newScore = (uint32_t)(dn.dist / 16.0f);
    if (newScore > _score) {
        _score = newScore;
        if (_score > getBestScore(GameId::DINO)) saveBestScore(GameId::DINO, _score);
    }

    dn.groundX -= dn.speed * dt;
    if (dn.groundX <= -32.0f) dn.groundX += 32.0f;
    dn.mtX -= dn.speed * 0.22f * dt;
    if (dn.mtX <= -80.0f) dn.mtX += 80.0f;

    for (int i = 0; i < 3; ++i) {
        dn.cloudX[i] -= 28.0f * dt;
        if (dn.cloudX[i] < -40.0f) {
            dn.cloudX[i] = TFT_WIDTH + 30.0f;
            dn.cloudY[i] = (int8_t)random(44, 108);
        }
    }

    // Jump physics + landing dust
    bool wasAir = (dn.dinoY < DN_GROUND_Y - 2.0f);
    dn.vy += 1080.0f * dt;
    dn.dinoY += dn.vy * dt;
    if (dn.dinoY >= DN_GROUND_Y) {
        dn.dinoY = DN_GROUND_Y;
        dn.vy = 0.0f;
        if (wasAir) {
            spawnFxBurst(dn.fx, 10, 4, 46.0f, DN_GROUND_Y - 1.0f, G_SUB, 12, 25.0f, 65.0f);
        }
    }

    // Spawn obstacles
    if (dn.spawnInMs <= dtMs) {
        for (int i = 0; i < 4; ++i) {
            if (!dn.obs[i].active) {
                dn.obs[i].active = true;
                dn.obs[i].x = TFT_WIDTH + 12.0f;
                int roll = (int)random(0, 100);
                if (_score >= 80 && roll < 28) {
                    dn.obs[i].type = 3; // Pterodactyl
                    dn.obs[i].w = 24; dn.obs[i].h = 14;
                    dn.obs[i].yOff = (random(0, 2) == 0) ? -28 : -44;
                } else if (roll < 55) {
                    dn.obs[i].type = 0; // Small cactus
                    dn.obs[i].w = 14; dn.obs[i].h = 26; dn.obs[i].yOff = 0;
                } else if (roll < 82) {
                    dn.obs[i].type = 1; // Tall cactus
                    dn.obs[i].w = 16; dn.obs[i].h = 36; dn.obs[i].yOff = 0;
                } else {
                    dn.obs[i].type = 2; // Double cluster
                    dn.obs[i].w = 26; dn.obs[i].h = 26; dn.obs[i].yOff = 0;
                }
                break;
            }
        }
        uint32_t minGap = max<uint32_t>(480, 950 - min<uint32_t>(_score, 400));
        dn.spawnInMs = (uint32_t)random(minGap, minGap + 450);
    } else {
        dn.spawnInMs -= dtMs;
    }

    // Update obstacles & forgiving hitbox
    int dH = dn.ducking ? 18 : 30;
    int dW = dn.ducking ? 26 : 20;
    int dX0 = 40, dY0 = (int)dn.dinoY - dH;

    for (int i = 0; i < 4; ++i) {
        auto& o = dn.obs[i];
        if (!o.active) continue;
        o.x -= dn.speed * dt;
        if (o.x + o.w < -8) {
            o.active = false;
            continue;
        }
        int oX0 = (int)o.x + 2;
        int oY1 = (int)DN_GROUND_Y + o.yOff;
        int oY0 = oY1 - o.h + 2;
        if (dX0 + dW - 3 >= oX0 && dX0 + 3 <= (int)o.x + o.w - 2 &&
            dY0 + dH - 2 >= oY0 && dY0 + 3 <= oY1) {
            _gameOver = true;
            saveBestScore(GameId::DINO, _score);
            break;
        }
    }

    dinoDraw();
    if (_present) _present();
}

void MiniGames::dinoDraw() {
    const auto& dn = _ex.dn;
    uint8_t mix = (uint8_t)constrain((int)(dn.nightMix * 255.0f), 0, 255);
    uint16_t skyCol = blend565(0x1927, G_BG, mix);
    uint16_t mtCol  = blend565(0x2189, 0x10C4, mix);
    uint16_t clCol  = blend565(0x320D, G_SEL, mix);
    uint16_t dinoCol = blend565(G_GREEN, G_CYAN, mix);
    uint16_t bellyCol = blend565(dinoCol, G_WHITE, 120);

    _g->fillScreen(skyCol);
    drawTopHud("Khủng long chạy", _score, getBestScore(GameId::DINO));

    // Twinkling night stars when nightMix > 0.25
    if (mix > 64) {
        static const uint16_t ST[6][2] = {{25,46},{88,64},{150,42},{210,58},{255,39},{302,70}};
        uint16_t sc = blend565(skyCol, G_WHITE, mix);
        for (int i = 0; i < 6; ++i) _g->drawPixel(ST[i][0], ST[i][1], sc);
    }

    // Smooth Sun <-> Crescent Moon transition
    _g->fillCircle(272, 54, 10, G_GOLD);
    if (mix > 90) {
        _g->fillCircle(276, 51, (int)(mix * 9 / 255), skyCol);
    }

    for (int i = 0; i < 3; ++i) {
        int cx = (int)dn.cloudX[i], cy = dn.cloudY[i];
        _g->fillRoundRect(cx, cy, 26, 8, 4, clCol);
        _g->fillCircle(cx + 8, cy, 5, clCol);
        _g->fillCircle(cx + 16, cy - 1, 6, clCol);
    }

    // Parallax distant desert mountains
    int gy = (int)DN_GROUND_Y;
    for (int mx = (int)dn.mtX; mx < TFT_WIDTH + 80; mx += 80) {
        _g->fillTriangle(mx, gy, mx + 32, gy - 32, mx + 64, gy, mtCol);
        _g->fillTriangle(mx + 42, gy, mx + 62, gy - 20, mx + 82, gy, blend565(mtCol, skyCol, 70));
    }

    // Ground & pebbles
    _g->fillRect(0, gy, TFT_WIDTH, TFT_HEIGHT - gy, G_PANEL);
    _g->drawFastHLine(0, gy, TFT_WIDTH, G_GREEN);
    _g->drawFastHLine(0, gy + 1, TFT_WIDTH, G_LINE);
    for (int px = (int)dn.groundX; px < TFT_WIDTH; px += 32) {
        _g->fillRect(px + 4, gy + 6, 8, 2, G_LINE);
        _g->fillRect(px + 20, gy + 14, 5, 2, G_DIM);
    }

    // Obstacles
    for (int i = 0; i < 4; ++i) {
        const auto& o = dn.obs[i];
        if (!o.active) continue;
        int x = (int)o.x;
        int yBot = gy + o.yOff;
        if (o.type == 3) {
            int cy = yBot - 7;
            _g->fillRoundRect(x + 2, cy - 3, 18, 7, 3, G_ACC);
            _g->fillTriangle(x - 2, cy, x + 4, cy - 3, x + 4, cy + 3, G_GOLD);
            _g->drawPixel(x + 5, cy - 1, G_WHITE);
            if (dn.legFrame == 0) _g->fillTriangle(x + 8, cy - 2, x + 16, cy - 11, x + 18, cy - 2, G_ORANGE);
            else                  _g->fillTriangle(x + 8, cy + 3, x + 16, cy + 11, x + 18, cy + 3, G_ORANGE);
        } else {
            drawBevelRect(_g, x + 4, yBot - o.h, o.w - 8, o.h, G_GREEN, 3);
            drawBevelRect(_g, x, yBot - o.h + 7, 5, 9, G_GREEN, 2);
            drawBevelRect(_g, x + o.w - 5, yBot - o.h + 10, 5, 9, G_GREEN, 2);
            if (o.type == 2) {
                drawBevelRect(_g, x + 15, yBot - o.h + 4, 7, o.h - 4, G_BLUE, 2);
            }
        }
    }

    // Dust particles
    for (int i = 0; i < 10; ++i) {
        if (dn.fx[i].life > 0) _g->fillRect((int)dn.fx[i].x, (int)dn.fx[i].y, 2, 2, dn.fx[i].col);
    }

    // Shaded Animated Dino sprite
    int dy = (int)dn.dinoY;
    if (dn.ducking) {
        drawBevelRect(_g, 36, dy - 18, 28, 12, dinoCol, 4);
        _g->fillRect(42, dy - 9, 18, 2, bellyCol);
        _g->fillCircle(59, dy - 14, 2, G_WHITE);
        _g->drawPixel(60, dy - 14, G_BG);
        _g->fillRect(dn.legFrame ? 42 : 48, dy - 6, 4, 6, dinoCol);
        _g->fillRect(dn.legFrame ? 52 : 44, dy - 6, 4, 6, dinoCol);
    } else {
        drawBevelRect(_g, 42, dy - 32, 16, 12, dinoCol, 4);
        _g->fillCircle(53, dy - 27, 2, G_WHITE);
        _g->drawPixel(54, dy - 27, G_BG);
        drawBevelRect(_g, 38, dy - 21, 14, 15, dinoCol, 3);
        _g->fillRect(45, dy - 19, 5, 9, bellyCol);
        _g->fillTriangle(32, dy - 18, 38, dy - 21, 38, dy - 10, dinoCol);
        int l1 = (dy < gy || dn.legFrame == 0) ? 6 : 3;
        int l2 = (dy < gy || dn.legFrame == 1) ? 6 : 3;
        _g->fillRect(40, dy - 6, 4, l1, dinoCol);
        _g->fillRect(47, dy - 6, 4, l2, dinoCol);
    }

    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("Lên/OK: Nhảy · Xuống: Cúi · Phải: Dừng", TFT_WIDTH / 2, 228);

    if (_paused) {
        drawOverlayBox("Tạm dừng", "Phải: Tiếp tục", "Back: Thoát");
    } else if (_gameOver) {
        char sc[32];
        snprintf(sc, sizeof(sc), "Điểm: %lu", (unsigned long)_score);
        drawOverlayBox("Va chướng ngại!", sc, "OK: Chơi lại · Back: Thoát");
    }
}

// ============================================================================
// GAME 7: SPACE SHOOTER (Bắn phi thuyền — 60 FPS)
// ============================================================================
static void spSpawnWave(MiniGames::ShooterState& sp) {
    int count = min(10, 5 + (int)sp.wave);
    for (int i = 0; i < 12; ++i) sp.ene[i].active = false;
    int cols = min(5, count);
    for (int i = 0; i < count; ++i) {
        int row = i / cols;
        int col = i % cols;
        auto& e = sp.ene[i];
        e.active = true;
        e.x = 38.0f + col * ((TFT_WIDTH - 76.0f) / max(1, cols - 1));
        e.y = 42.0f + row * 28.0f;
        e.phase = (float)(i * 0.7f);
        e.type = (row == 0 && sp.wave >= 2) ? 2 : ((i & 1) && sp.wave >= 3 ? 1 : 0);
        e.hp = (e.type == 2) ? 3 : ((e.type == 1) ? 2 : 1);
    }
    sp.bannerUntilMs = millis() + 1100UL;
}

static void spBurst(MiniGames::ShooterState& sp, float x, float y, uint16_t col) {
    int spawned = 0;
    for (int i = 0; i < 18 && spawned < 6; ++i) {
        if (sp.part[i].life == 0) {
            sp.part[i].x = x;
            sp.part[i].y = y;
            float ang = (float)random(0, 628) / 100.0f;
            float spd = 45.0f + (float)random(0, 80);
            sp.part[i].vx = cosf(ang) * spd;
            sp.part[i].vy = sinf(ang) * spd;
            sp.part[i].col = col;
            sp.part[i].life = 14;
            spawned++;
        }
    }
}

void MiniGames::shooterReset() {
    memset(&_ex.sp, 0, sizeof(_ex.sp));
    _score = 0;
    _paused = false;
    _gameOver = false;
    auto& sp = _ex.sp;
    sp.shipX = TFT_WIDTH * 0.5f;
    sp.shipVx = 0.0f;
    sp.lives = 3;
    sp.wave = 1;
    for (int i = 0; i < 20; ++i) {
        sp.stars[i].x = (int16_t)random(4, TFT_WIDTH - 4);
        sp.stars[i].y = (float)random(28, TFT_HEIGHT - 4);
        sp.stars[i].spd = (uint8_t)random(18, 65);
    }
    spSpawnWave(sp);
    sp.lastMs = millis();
    sp.lastFireMs = sp.lastMs;
}

void MiniGames::shooterInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    auto& sp = _ex.sp;
    if (ev == BtnEvent::OK) {
        if (_gameOver) shooterReset();
        else { _paused = !_paused; sp.lastMs = millis(); }
        shooterDraw();
        if (_present) _present();
        return;
    }
    if (_paused || _gameOver) return;
    if (ev == BtnEvent::LEFT) {
        if (fabsf(sp.shipVx) < 90.0f) sp.shipVx = -165.0f;
    } else if (ev == BtnEvent::RIGHT) {
        if (fabsf(sp.shipVx) < 90.0f) sp.shipVx = 165.0f;
    }
}

void MiniGames::shooterTick(uint32_t now) {
    auto& sp = _ex.sp;
    if (_paused || _gameOver) return;
    if (now - sp.lastMs < 14) return;
    float dt = min(0.04f, (now - sp.lastMs) / 1000.0f);
    sp.lastMs = now;

    if (sp.dblUntilMs && (int32_t)(now - sp.dblUntilMs) >= 0) sp.dblUntilMs = 0;
    if (sp.shieldUntilMs && (int32_t)(now - sp.shieldUntilMs) >= 0) sp.shieldUntilMs = 0;

    // Real-time continuous ship velocity from debounced heldMask()
    uint8_t held = Buttons::heldMask();
    int dir = ((held & BTN_HOLD_RIGHT) ? 1 : 0) - ((held & BTN_HOLD_LEFT) ? 1 : 0);
    if (dir != 0) {
        sp.shipVx = constrain(sp.shipVx + (float)dir * 2300.0f * dt, -265.0f, 265.0f);
    } else {
        float dec = 2500.0f * dt;
        if (fabsf(sp.shipVx) <= dec) sp.shipVx = 0.0f;
        else sp.shipVx += (sp.shipVx > 0.0f ? -dec : dec);
    }
    sp.shipX += sp.shipVx * dt;
    if (sp.shipX < 16.0f) { sp.shipX = 16.0f; sp.shipVx = 0.0f; }
    else if (sp.shipX > (float)(TFT_WIDTH - 16)) { sp.shipX = (float)(TFT_WIDTH - 16); sp.shipVx = 0.0f; }

    // Starfield
    for (int i = 0; i < 20; ++i) {
        sp.stars[i].y += sp.stars[i].spd * dt;
        if (sp.stars[i].y >= TFT_HEIGHT) {
            sp.stars[i].y = 28.0f;
            sp.stars[i].x = (int16_t)random(4, TFT_WIDTH - 4);
        }
    }

    // Particles & enemy hit-flash decay
    stepFx(sp.part, 18, dt, 35.0f);
    for (int i = 0; i < 12; ++i) {
        if (sp.eneFlash[i] > 0) sp.eneFlash[i]--;
    }

    // Auto-fire player bullets
    uint32_t firePeriod = sp.dblUntilMs ? 185UL : 230UL;
    if (now - sp.lastFireMs >= firePeriod) {
        sp.lastFireMs = now;
        auto fireOne = [&](float ox, float vx) {
            for (int i = 0; i < 22; ++i) {
                if (!sp.bul[i].active) {
                    sp.bul[i] = {sp.shipX + ox, 204.0f, vx, -280.0f, true, false};
                    break;
                }
            }
        };
        if (sp.dblUntilMs) { fireOne(-6.0f, -14.0f); fireOne(6.0f, 14.0f); }
        else               { fireOne(0.0f, 0.0f); }
    }

    // Powerup drop
    if (sp.puActive) {
        sp.puY += 75.0f * dt;
        if (fabsf(sp.puX - sp.shipX) < 16.0f && sp.puY >= 204.0f && sp.puY <= 228.0f) {
            sp.puActive = false;
            if (sp.puType == 1)      sp.dblUntilMs = now + 9000UL;
            else if (sp.puType == 2) sp.shieldUntilMs = now + 8000UL;
            else if (sp.lives < 5)   sp.lives++;
            _score += 20;
        } else if (sp.puY > TFT_HEIGHT + 8) {
            sp.puActive = false;
        }
    }

    // Enemies movement & random enemy fire
    int alive = 0;
    float sway = sinf(now * 0.0022f) * 28.0f * dt;
    float fall = (8.5f + min<float>(16.0f, sp.wave * 1.6f)) * dt;
    for (int i = 0; i < 12; ++i) {
        auto& e = sp.ene[i];
        if (!e.active) continue;
        alive++;
        e.x = constrain(e.x + sway * ((e.type == 1) ? 1.4f : 1.0f), 14.0f, (float)(TFT_WIDTH - 14));
        e.y += fall;
        if (e.y >= 206.0f) {
            e.active = false;
            if (!sp.shieldUntilMs) {
                sp.hitFlashMs = now;
                if (sp.lives > 1) sp.lives--;
                else { sp.lives = 0; _gameOver = true; }
            }
            continue;
        }
        if (random(0, 1000) < (6 + sp.wave * 2)) {
            for (int b = 0; b < 22; ++b) {
                if (!sp.bul[b].active) {
                    sp.bul[b] = {e.x, e.y + 8.0f, 0.0f, 135.0f + sp.wave * 8.0f, true, true};
                    break;
                }
            }
        }
    }

    // Bullets collision
    for (int i = 0; i < 22; ++i) {
        auto& b = sp.bul[i];
        if (!b.active) continue;
        b.x += b.vx * dt;
        b.y += b.vy * dt;
        if (b.y < 28 || b.y > TFT_HEIGHT + 6) { b.active = false; continue; }

        if (b.fromEnemy) {
            if (fabsf(b.x - sp.shipX) < 11.0f && b.y >= 205.0f && b.y <= 226.0f) {
                b.active = false;
                if (!sp.shieldUntilMs) {
                    sp.hitFlashMs = now;
                    spBurst(sp, sp.shipX, 214.0f, G_ACC);
                    if (sp.lives > 1) sp.lives--;
                    else { sp.lives = 0; _gameOver = true; }
                }
            }
        } else {
            for (int eIdx = 0; eIdx < 12; ++eIdx) {
                auto& e = sp.ene[eIdx];
                if (!e.active) continue;
                if (fabsf(b.x - e.x) <= 13.0f && fabsf(b.y - e.y) <= 10.0f) {
                    b.active = false;
                    e.hp--;
                    sp.eneFlash[eIdx] = 3;
                    if (e.hp == 0) {
                        e.active = false;
                        alive--;
                        spBurst(sp, e.x, e.y, (e.type == 2) ? G_PURPLE : G_ORANGE);
                        _score += (e.type == 2) ? 30 : 15;
                        if (!sp.puActive && random(0, 100) < 15) {
                            sp.puActive = true;
                            sp.puX = e.x; sp.puY = e.y;
                            sp.puType = (uint8_t)random(1, 4);
                        }
                    } else {
                        spBurst(sp, b.x, b.y, G_GOLD);
                    }
                    break;
                }
            }
        }
    }

    if (_score > getBestScore(GameId::SHOOTER)) saveBestScore(GameId::SHOOTER, _score);
    if (_gameOver) saveBestScore(GameId::SHOOTER, _score);
    else if (alive == 0) {
        _score += 50;
        if (sp.wave < 99) sp.wave++;
        spSpawnWave(sp);
    }

    shooterDraw();
    if (_present) _present();
}

void MiniGames::shooterDraw() {
    const auto& sp = _ex.sp;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    // Subtle deep-space nebula glow accents
    _g->fillCircle(80, 110, 48, 0x1084);
    _g->fillCircle(245, 165, 56, 0x0885);
    drawTopHud("Bắn phi thuyền", _score, getBestScore(GameId::SHOOTER));

    for (int i = 0; i < 20; ++i) {
        uint16_t sc = (sp.stars[i].spd > 48) ? G_WHITE : ((sp.stars[i].spd > 30) ? G_SUB : G_DIM);
        _g->drawPixel(sp.stars[i].x, (int)sp.stars[i].y, sc);
        if (sp.stars[i].spd > 52) _g->drawPixel(sp.stars[i].x, (int)sp.stars[i].y - 1, G_DIM);
    }

    // Lives & wave badge
    char wbuf[16];
    snprintf(wbuf, sizeof(wbuf), "Đợt %u", (unsigned)sp.wave);
    _g->setFont(_fontSm);
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(G_CYAN, G_BG);
    _g->drawString(wbuf, 8, 34);
    for (int i = 0; i < (int)sp.lives; ++i) {
        _g->fillCircle(TFT_WIDTH - 12 - i * 11, 34, 4, G_GREEN);
        _g->drawPixel(TFT_WIDTH - 13 - i * 11, 32, G_WHITE);
    }

    // Shaded Alien Enemies with hit flash & mini HP bar
    for (int i = 0; i < 12; ++i) {
        const auto& e = sp.ene[i];
        if (!e.active) continue;
        int ex = (int)e.x, ey = (int)e.y;
        uint16_t ec = sp.eneFlash[i] ? G_WHITE : ((e.type == 2) ? G_PURPLE : ((e.type == 1) ? G_GOLD : G_ACC));
        _g->fillTriangle(ex - 13, ey + 2, ex - 8, ey - 5, ex - 8, ey + 5, blend565(ec, G_BG, 60));
        _g->fillTriangle(ex + 13, ey + 2, ex + 8, ey - 5, ex + 8, ey + 5, blend565(ec, G_BG, 60));
        drawBevelRect(_g, ex - 9, ey - 6, 18, 11, ec, 4);
        _g->fillRect(ex - 5, ey - 2, 3, 3, G_BG);
        _g->fillRect(ex + 2, ey - 2, 3, 3, G_BG);
        _g->drawPixel(ex, ey + 2, G_GOLD);
        if (e.type >= 1 && e.hp > 0) {
            uint8_t maxHp = (e.type == 2) ? 3 : 2;
            if (e.hp < maxHp) {
                _g->fillRect(ex - 9, ey - 10, 18, 2, G_LINE);
                _g->fillRect(ex - 9, ey - 10, (18 * e.hp) / maxHp, 2, G_GREEN);
            }
        }
    }

    // Powerup with halo
    if (sp.puActive) {
        uint16_t pc = (sp.puType == 1) ? G_CYAN : ((sp.puType == 2) ? G_BLUE : G_GREEN);
        const char* lbl = (sp.puType == 1) ? "2X" : ((sp.puType == 2) ? "S" : "+");
        if ((now / 150) & 1) _g->drawCircle((int)sp.puX, (int)sp.puY, 9, G_WHITE);
        _g->fillCircle((int)sp.puX, (int)sp.puY, 7, pc);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(G_BG, pc);
        _g->drawString(lbl, (int)sp.puX, (int)sp.puY);
    }

    // Glowing dual-core lasers & plasma bolts
    for (int i = 0; i < 22; ++i) {
        if (!sp.bul[i].active) continue;
        int bx = (int)sp.bul[i].x, by = (int)sp.bul[i].y;
        if (sp.bul[i].fromEnemy) {
            _g->fillCircle(bx, by, 4, blend565(G_BG, G_ACC, 130));
            _g->fillCircle(bx, by, 2, G_GOLD);
        } else {
            _g->fillRect(bx - 2, by - 6, 5, 10, blend565(G_BG, G_CYAN, 120));
            _g->fillRect(bx, by - 5, 2, 8, G_WHITE);
        }
    }

    // Explosion particles
    for (int i = 0; i < 18; ++i) {
        if (sp.part[i].life > 0) _g->fillCircle((int)sp.part[i].x, (int)sp.part[i].y, (sp.part[i].life > 7) ? 2 : 1, sp.part[i].col);
    }

    // Animated Player Ship with banking tilt & flickering thruster flame
    int sx = (int)roundf(sp.shipX);
    int bank = constrain((int)(sp.shipVx / 95.0f), -2, 2);
    if (sp.shieldUntilMs) {
        _g->drawCircle(sx, 215, 16, ((now / 120) & 1) ? G_CYAN : G_BLUE);
    }
    int flLen = 5 + ((now / 55) % 4) * 2;
    _g->fillTriangle(sx - 4, 224, sx + 4, 224, sx - bank, 224 + flLen, G_ORANGE);
    _g->fillTriangle(sx - 2, 224, sx + 2, 224, sx - bank / 2, 224 + flLen - 2, G_GOLD);
    _g->fillTriangle(sx + bank, 203, sx - 12, 224, sx + 12, 224, G_BLUE);
    _g->fillTriangle(sx + bank, 208, sx - 6, 222, sx + 6, 222, G_CYAN);
    _g->fillTriangle(sx + bank, 211, sx - 3, 219, sx + 3, 219, G_WHITE);

    // Damage vignette edge flash
    if (sp.hitFlashMs != 0 && (now - sp.hitFlashMs) < 150) {
        _g->drawRect(0, 27, TFT_WIDTH, TFT_HEIGHT - 27, G_ACC);
        _g->drawRect(1, 28, TFT_WIDTH - 2, TFT_HEIGHT - 29, G_ACC);
    }

    if (sp.bannerUntilMs && (int32_t)(now - sp.bannerUntilMs) < 0 && !_paused && !_gameOver) {
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(G_GOLD, G_BG);
        _g->drawString(wbuf, TFT_WIDTH / 2, 134);
    }
    if (_paused) {
        drawOverlayBox("Tạm dừng", "OK: Tiếp tục", "Back: Thoát");
    } else if (_gameOver) {
        char sc[32];
        snprintf(sc, sizeof(sc), "Điểm: %lu", (unsigned long)_score);
        drawOverlayBox("Phi thuyền nổ!", sc, "OK: Chơi lại · Back: Thoát");
    }
}

// ============================================================================
// GAME 8: PONG AI (Bóng bàn Neon — 60 FPS)
// ============================================================================
static void pgServeBall(MiniGames::PongState& pg, int8_t dir) {
    pg.bx = TFT_WIDTH * 0.5f;
    pg.by = 132.0f;
    float spd = 165.0f + min<float>(65.0f, (pg.p1Pts + pg.aiPts) * 8.0f);
    float ang = ((float)random(-35, 36)) * 0.014f;
    pg.vx = dir * cosf(ang) * spd;
    pg.vy = sinf(ang) * spd;
    for (int i = 0; i < 8; ++i) {
        pg.trailX[i] = pg.bx;
        pg.trailY[i] = pg.by;
    }
    pg.trailHead = 0;
    pg.serving = true;
    pg.serveUntilMs = millis() + 620UL;
}

void MiniGames::pongReset() {
    memset(&_ex.pg, 0, sizeof(_ex.pg));
    _score = 0;
    _paused = false;
    _gameOver = false;
    auto& pg = _ex.pg;
    pg.p1Y = 132.0f;
    pg.p1Vy = 0.0f;
    pg.aiY = 132.0f;
    pgServeBall(pg, 1);
    pg.lastMs = millis();
}

void MiniGames::pongInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    auto& pg = _ex.pg;
    if (ev == BtnEvent::OK) {
        if (_gameOver) pongReset();
        else { _paused = !_paused; pg.lastMs = millis(); }
        pongDraw();
        if (_present) _present();
        return;
    }
    if (_paused || _gameOver) return;
    if (ev == BtnEvent::UP) {
        if (fabsf(pg.p1Vy) < 90.0f) pg.p1Vy = -175.0f;
    } else if (ev == BtnEvent::DOWN) {
        if (fabsf(pg.p1Vy) < 90.0f) pg.p1Vy = 175.0f;
    }
}

void MiniGames::pongTick(uint32_t now) {
    auto& pg = _ex.pg;
    if (_paused || _gameOver) return;
    if (now - pg.lastMs < 14) return;
    float dt = min(0.04f, (now - pg.lastMs) / 1000.0f);
    pg.lastMs = now;

    stepFx(pg.fx, 12, dt, 0.0f);

    // Real-time continuous paddle velocity from debounced heldMask()
    uint8_t held = Buttons::heldMask();
    int dir = ((held & BTN_HOLD_DOWN) ? 1 : 0) - ((held & BTN_HOLD_UP) ? 1 : 0);
    if (dir != 0) {
        pg.p1Vy = constrain(pg.p1Vy + (float)dir * 2300.0f * dt, -265.0f, 265.0f);
    } else {
        float dec = 2500.0f * dt;
        if (fabsf(pg.p1Vy) <= dec) pg.p1Vy = 0.0f;
        else pg.p1Vy += (pg.p1Vy > 0.0f ? -dec : dec);
    }
    pg.p1Y += pg.p1Vy * dt;
    if (pg.p1Y < 52.0f) { pg.p1Y = 52.0f; pg.p1Vy = 0.0f; }
    else if (pg.p1Y > 214.0f) { pg.p1Y = 214.0f; pg.p1Vy = 0.0f; }

    // AI paddle tracks ball with fair human-like speed
    float aiTgt = (pg.vx > 0) ? pg.by : 132.0f;
    float aiSpd = 128.0f + min<float>(65.0f, pg.p1Pts * 9.0f);
    if (pg.aiY < aiTgt - 3.0f)      pg.aiY = min(214.0f, pg.aiY + aiSpd * dt);
    else if (pg.aiY > aiTgt + 3.0f) pg.aiY = max(52.0f, pg.aiY - aiSpd * dt);

    if (pg.serving) {
        if ((int32_t)(now - pg.serveUntilMs) >= 0) pg.serving = false;
        pongDraw();
        if (_present) _present();
        return;
    }

    pg.trailHead = (pg.trailHead + 1) % 8;
    pg.trailX[pg.trailHead] = pg.bx;
    pg.trailY[pg.trailHead] = pg.by;

    pg.bx += pg.vx * dt;
    pg.by += pg.vy * dt;

    constexpr float BALL_R = 5.0f;
    if (pg.by <= 30.0f + BALL_R)  {
        pg.by = 30.0f + BALL_R; pg.vy = fabsf(pg.vy);
        spawnFxBurst(pg.fx, 12, 5, pg.bx, 31.0f, G_CYAN, 12, 40.0f, 110.0f);
    }
    if (pg.by >= 236.0f - BALL_R) {
        pg.by = 236.0f - BALL_R; pg.vy = -fabsf(pg.vy);
        spawnFxBurst(pg.fx, 12, 5, pg.bx, 235.0f, G_CYAN, 12, 40.0f, 110.0f);
    }

    // Left paddle (Player)
    if (pg.vx < 0 && pg.bx <= 22.0f + BALL_R && pg.bx >= 12.0f && fabsf(pg.by - pg.p1Y) <= 25.0f) {
        float off = (pg.by - pg.p1Y) / 24.0f;
        float spd = min(310.0f, sqrtf(pg.vx * pg.vx + pg.vy * pg.vy) * 1.045f);
        float ang = off * 1.05f;
        pg.vx = cosf(ang) * spd;
        pg.vy = sinf(ang) * spd;
        pg.bx = 22.0f + BALL_R;
        pg.p1FlashMs = now;
        spawnFxBurst(pg.fx, 12, 7, 22.0f, pg.by, G_CYAN, 14, 50.0f, 140.0f);
    }
    // Right paddle (AI)
    if (pg.vx > 0 && pg.bx >= TFT_WIDTH - 22.0f - BALL_R && pg.bx <= TFT_WIDTH - 12.0f && fabsf(pg.by - pg.aiY) <= 25.0f) {
        float off = (pg.by - pg.aiY) / 24.0f;
        float spd = min(310.0f, sqrtf(pg.vx * pg.vx + pg.vy * pg.vy) * 1.04f);
        float ang = off * 1.05f;
        pg.vx = -cosf(ang) * spd;
        pg.vy = sinf(ang) * spd;
        pg.bx = TFT_WIDTH - 22.0f - BALL_R;
        pg.aiFlashMs = now;
        spawnFxBurst(pg.fx, 12, 7, TFT_WIDTH - 22.0f, pg.by, G_ORANGE, 14, 50.0f, 140.0f);
    }

    if (pg.bx < 0.0f) {
        pg.aiPts++;
        if (pg.aiPts >= 7) {
            _gameOver = true;
            pg.playerWon = false;
            saveBestScore(GameId::PONG, _score);
        } else {
            pgServeBall(pg, 1);
        }
    } else if (pg.bx > TFT_WIDTH) {
        pg.p1Pts++;
        _score += 10;
        if (_score > getBestScore(GameId::PONG)) saveBestScore(GameId::PONG, _score);
        if (pg.p1Pts >= 7) {
            _score += 30;
            saveBestScore(GameId::PONG, _score);
            pg.p1Pts = 0;
            pg.aiPts = 0;
            pgServeBall(pg, -1);
        } else {
            pgServeBall(pg, -1);
        }
    }

    pongDraw();
    if (_present) _present();
}

void MiniGames::pongDraw() {
    const auto& pg = _ex.pg;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Bóng bàn AI", _score, getBestScore(GameId::PONG));

    // Neon arena lines & center circle
    _g->drawFastVLine(2, 30, 206, blend565(G_BG, G_CYAN, 70));
    _g->drawFastVLine(TFT_WIDTH - 3, 30, 206, blend565(G_BG, G_ORANGE, 70));
    _g->drawFastHLine(0, 29, TFT_WIDTH, G_CYAN);
    _g->drawFastHLine(0, 237, TFT_WIDTH, G_CYAN);
    _g->drawCircle(TFT_WIDTH / 2, 133, 30, G_LINE);
    _g->fillCircle(TFT_WIDTH / 2, 133, 3, G_LINE);
    for (int y = 34; y < 234; y += 12) {
        _g->drawFastVLine(TFT_WIDTH / 2, y, 6, G_LINE);
    }

    // Scoreboard on court
    char sL[8], sR[8];
    snprintf(sL, sizeof(sL), "%u", (unsigned)pg.p1Pts);
    snprintf(sR, sizeof(sR), "%u", (unsigned)pg.aiPts);
    _g->setFont(_fontLg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_CYAN, G_BG);
    _g->drawString(sL, 124, 52);
    _g->setTextColor(G_ORANGE, G_BG);
    _g->drawString(sR, 196, 52);

    // 3D beveled neon paddles with hit flash
    uint16_t p1c = (pg.p1FlashMs != 0 && (now - pg.p1FlashMs) < 90) ? G_WHITE : G_CYAN;
    uint16_t aic = (pg.aiFlashMs != 0 && (now - pg.aiFlashMs) < 90) ? G_WHITE : G_ORANGE;
    drawBevelRect(_g, 14, (int)roundf(pg.p1Y) - 22, 8, 44, p1c, 3);
    drawBevelRect(_g, TFT_WIDTH - 22, (int)roundf(pg.aiY) - 22, 8, 44, aic, 3);

    // Bounce sparks
    for (int i = 0; i < 12; ++i) {
        if (pg.fx[i].life > 0) _g->fillCircle((int)pg.fx[i].x, (int)pg.fx[i].y, 2, pg.fx[i].col);
    }

    // 8-step glowing comet trail + ball
    for (int i = 1; i <= 7; ++i) {
        int idx = (pg.trailHead + i) % 8;
        uint16_t tc = blend565(G_BG, G_CYAN, (uint8_t)(i * 30));
        _g->fillCircle((int)roundf(pg.trailX[idx]), (int)roundf(pg.trailY[idx]), max(1, (i + 1) / 2), tc);
    }
    int bx = (int)roundf(pg.bx), by = (int)roundf(pg.by);
    if (pg.serving && (int32_t)(pg.serveUntilMs - now) > 0) {
        int sr = 7 + (int)((pg.serveUntilMs - now) * 16UL / 620UL);
        _g->drawCircle(bx, by, sr, G_CYAN);
    }
    _g->drawCircle(bx, by, 6, blend565(G_BG, G_CYAN, 110));
    _g->fillCircle(bx, by, 5, G_WHITE);

    if (_paused) {
        drawOverlayBox("Tạm dừng", "OK: Tiếp tục", "Back: Thoát");
    } else if (_gameOver) {
        char sc[32];
        snprintf(sc, sizeof(sc), "Điểm: %lu · AI thắng 7", (unsigned long)_score);
        drawOverlayBox("Hết ván!", sc, "OK: Chơi lại · Back: Thoát");
    }
}

// ============================================================================
// GAME 9: SOKOBAN (Đẩy thùng — 12 Màn BFS Xác thực + Smooth Glide + Undo)
// ============================================================================
static constexpr int SK_LEVEL_CNT = 12;
static const char* const SK_LEVELS[SK_LEVEL_CNT][9] = {
    {"##########","#   ..   #","#  #$$#  #","# @ $  . #","#  #$##  #","#   .    #","##########",nullptr,nullptr},
    {"########","#   .  #","# $ ##.#","# @ $  #","#      #","########",nullptr,nullptr,nullptr},
    {"#########","#       #","# $ . $ #","# # . # #","# @$.   #","#       #","#########",nullptr,nullptr},
    {"########","#  #   #","# $$@  #","#  #  .#","# ..$  #","#      #","########",nullptr,nullptr},
    {"#########","#.  #   #","# $ $ @ #","#  .# # #","#   $   #","#   .   #","#########",nullptr,nullptr},
    {"##########","#   #    #","# $ # $  #","#  ...   #","# $ # @  #","#        #","##########",nullptr,nullptr},
    {"#########","#  ...  #","# # # # #","# $ $ $ #","#   @   #","#########",nullptr,nullptr,nullptr},
    {"##########","# .   .  #","# #$$$#  #","#  @     #","#  #.##  #","#   $ .  #","##########",nullptr,nullptr},
    {"########","#  ..  #","# #$$# #","# @ $  #","# # .# #","#      #","########",nullptr,nullptr},
    {"#########","#  ...  #","# #$$$# #","# @     #","# # # # #","#       #","#########",nullptr,nullptr},
    {"#########","#   ..  #","# #$#$# #","# @  $ .#","#   #   #","#########",nullptr,nullptr,nullptr},
    {"#########","# .#.   #","# $$$$  #","# . @ . #","#       #","#########",nullptr,nullptr,nullptr},
};

void MiniGames::sokobanReset() {
    _score = 1;
    sokobanLoad(0);
}

void MiniGames::sokobanLoad(uint8_t lvl) {
    memset(&_ex.sk, 0, sizeof(_ex.sk));
    auto& sk = _ex.sk;
    sk.level = lvl % SK_LEVEL_CNT;
    sk.faceDy = 1;
    _paused = false;
    _gameOver = false;
    for (int r = 0; r < 9; ++r) {
        const char* row = SK_LEVELS[sk.level][r];
        if (!row) {
            for (int c = 0; c < 12; ++c) sk.grid[r][c] = 1;
            continue;
        }
        int len = (int)strlen(row);
        for (int c = 0; c < 12; ++c) {
            if (c >= len) { sk.grid[r][c] = 1; continue; }
            char ch = row[c];
            if (ch == '#') sk.grid[r][c] = 1;
            else if (ch == '.') sk.grid[r][c] = 2;
            else if (ch == '$') sk.grid[r][c] = 3;
            else if (ch == '*') sk.grid[r][c] = 4;
            else {
                sk.grid[r][c] = (ch == '+') ? 2 : 0;
                if (ch == '@' || ch == '+') { sk.px = c; sk.py = r; sk.fromPx = c; sk.fromPy = r; }
            }
        }
    }
}

static bool skTryMove(MiniGames::SokobanState& sk, int8_t dx, int8_t dy) {
    sk.faceDx = dx; sk.faceDy = dy;
    int nx = sk.px + dx, ny = sk.py + dy;
    if (nx < 0 || nx >= 12 || ny < 0 || ny >= 9) return false;
    uint8_t dest = sk.grid[ny][nx];
    if (dest == 1) return false;

    bool pushed = false;
    if (dest == 3 || dest == 4) {
        int nnx = nx + dx, nny = ny + dy;
        if (nnx < 0 || nnx >= 12 || nny < 0 || nny >= 9) return false;
        uint8_t bdest = sk.grid[nny][nnx];
        if (bdest == 1 || bdest == 3 || bdest == 4) return false;
        sk.grid[ny][nx]   = (dest == 4) ? 2 : 0;
        sk.grid[nny][nnx] = (bdest == 2) ? 4 : 3;
        sk.boxFromX = (int8_t)nx; sk.boxFromY = (int8_t)ny;
        sk.boxToX = (int8_t)nnx; sk.boxToY = (int8_t)nny;
        pushed = true;
    }

    sk.undo[sk.undoHead] = {dx, dy, pushed};
    sk.undoHead = (sk.undoHead + 1) % 40;
    if (sk.undoCnt < 40) sk.undoCnt++;

    sk.fromPx = sk.px; sk.fromPy = sk.py;
    sk.px = nx; sk.py = ny;
    sk.animBox = pushed;
    sk.anim = true;
    sk.animT0 = millis();
    sk.moves++;

    bool won = true;
    for (int r = 0; r < 9 && won; ++r) {
        for (int c = 0; c < 12; ++c) {
            if (sk.grid[r][c] == 3) { won = false; break; }
        }
    }
    if (won) sk.levelWon = true;
    return true;
}

void MiniGames::sokobanInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    auto& sk = _ex.sk;
    if (ev == BtnEvent::OK) {
        if (sk.levelWon) {
            uint8_t next = sk.level + 1;
            if (next >= SK_LEVEL_CNT) { next = 0; _score = SK_LEVEL_CNT; }
            else _score = max<uint32_t>(_score, next + 1);
            sokobanLoad(next);
            sokobanDraw();
            if (_present) _present();
            return;
        }
        // Smooth animated 1-step Undo
        if (sk.undoCnt > 0) {
            sk.undoHead = (sk.undoHead + 39) % 40;
            sk.undoCnt--;
            auto st = sk.undo[sk.undoHead];
            sk.fromPx = sk.px; sk.fromPy = sk.py;
            sk.faceDx = st.dx; sk.faceDy = st.dy;
            if (st.pushed) {
                int bx = sk.px + st.dx, by = sk.py + st.dy;
                int prevPx = sk.px - st.dx, prevPy = sk.py - st.dy;
                sk.grid[by][bx] = (sk.grid[by][bx] == 4) ? 2 : 0;
                sk.grid[sk.py][sk.px] = (sk.grid[sk.py][sk.px] == 2) ? 4 : 3;
                sk.boxFromX = (int8_t)bx; sk.boxFromY = (int8_t)by;
                sk.boxToX = sk.px; sk.boxToY = sk.py;
                sk.animBox = true;
                sk.px = prevPx; sk.py = prevPy;
            } else {
                sk.animBox = false;
                sk.px -= st.dx; sk.py -= st.dy;
            }
            sk.anim = true;
            sk.animT0 = millis();
            if (sk.moves > 0) sk.moves--;
            sokobanDraw();
            if (_present) _present();
        }
        return;
    }

    if (sk.levelWon) return;
    int8_t dx = 0, dy = 0;
    if (ev == BtnEvent::UP)         dy = -1;
    else if (ev == BtnEvent::DOWN)  dy = 1;
    else if (ev == BtnEvent::LEFT)  dx = -1;
    else if (ev == BtnEvent::RIGHT) dx = 1;
    else return;

    sk.lastHoldStepMs = millis();
    skTryMove(sk, dx, dy);
    if (sk.levelWon) saveBestScore(GameId::SOKOBAN, sk.level + 1);
    sokobanDraw();
    if (_present) _present();
}

void MiniGames::sokobanTick(uint32_t now) {
    auto& sk = _ex.sk;
    bool finishAnim = false;
    if (sk.anim && (now - sk.animT0 >= 110UL)) {
        sk.anim = false;
        finishAnim = true;
    }

    // Continuous smooth walking/pushing when direction held
    if (!sk.anim && !sk.levelWon && (now - sk.lastHoldStepMs >= 115UL)) {
        uint8_t held = Buttons::heldMask();
        int8_t dx = ((held & BTN_HOLD_RIGHT) ? 1 : 0) - ((held & BTN_HOLD_LEFT) ? 1 : 0);
        int8_t dy = ((held & BTN_HOLD_DOWN) ? 1 : 0) - ((held & BTN_HOLD_UP) ? 1 : 0);
        if ((dx != 0) ^ (dy != 0)) {
            sk.lastHoldStepMs = now;
            if (skTryMove(sk, dx, dy)) {
                if (sk.levelWon) saveBestScore(GameId::SOKOBAN, sk.level + 1);
                finishAnim = true;
            }
        }
    }

    if (finishAnim || (sk.anim && (now - _lastTickMs >= 14))) {
        _lastTickMs = now;
        sokobanDraw();
        if (_present) _present();
    }
}

static void drawSokobanCrate(lgfx::LGFXBase* g, int x, int y, int cs, bool onGoal) {
    uint16_t bc = onGoal ? G_GREEN : G_WOOD;
    MiniGames::drawBevelRect(g, x + 2, y + 2, cs - 4, cs - 4, bc, 4);
    uint16_t trim = onGoal ? G_WHITE : G_GOLD;
    g->drawRect(x + 4, y + 4, cs - 8, cs - 8, trim);
    if (onGoal) {
        int cx = x + cs / 2, cy = y + cs / 2;
        g->drawLine(cx - 4, cy, cx - 1, cy + 3, G_WHITE);
        g->drawLine(cx - 1, cy + 3, cx + 4, cy - 3, G_WHITE);
    } else {
        g->drawLine(x + 5, y + 5, x + cs - 6, y + cs - 6, trim);
        g->drawLine(x + cs - 6, y + 5, x + 5, y + cs - 6, trim);
    }
}

void MiniGames::sokobanDraw() {
    const auto& sk = _ex.sk;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Đẩy thùng", sk.level + 1, getBestScore(GameId::SOKOBAN));

    int rows = 0, cols = 0;
    for (int r = 0; r < 9; ++r) {
        if (SK_LEVELS[sk.level][r]) {
            rows++;
            cols = max(cols, (int)strlen(SK_LEVELS[sk.level][r]));
        }
    }
    const int cs = min(22, min(280 / max(1, cols), 178 / max(1, rows)));
    const int ox = (TFT_WIDTH - cols * cs) / 2;
    const int oy = 32 + (178 - rows * cs) / 2;

    float e = 1.0f;
    if (sk.anim) {
        float t = min(1.0f, (float)(now - sk.animT0) / 110.0f);
        float u = 1.0f - t;
        e = 1.0f - u * u;
    }

    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            int x = ox + c * cs;
            int y = oy + r * cs;
            uint8_t cell = sk.grid[r][c];
            if (cell == 1) {
                drawBevelRect(_g, x + 1, y + 1, cs - 2, cs - 2, G_SEL, 3);
                _g->drawFastHLine(x + 2, y + cs / 2, cs - 4, G_LINE);
                _g->drawFastVLine(x + cs / 2, y + 2, cs / 2 - 2, G_LINE);
            } else {
                uint16_t fl = ((r + c) & 1) ? G_PANEL : blend565(G_PANEL, G_BG, 75);
                _g->fillRect(x, y, cs, cs, fl);
                if (cell == 2 || (sk.anim && sk.animBox && r == sk.boxToY && c == sk.boxToX && cell == 4)) {
                    int gx = x + cs / 2, gy = y + cs / 2, gr = max(4, cs / 4);
                    _g->drawCircle(gx, gy, gr, G_ACC);
                    _g->fillCircle(gx, gy, max(2, gr - 2), G_ACC);
                    _g->drawPixel(gx - 1, gy - 1, G_WHITE);
                }
                if ((cell == 3 || cell == 4) && !(sk.anim && sk.animBox && r == sk.boxToY && c == sk.boxToX)) {
                    drawSokobanCrate(_g, x, y, cs, cell == 4);
                }
            }
        }
    }

    // Animated moving crate (if pushed/undone)
    if (sk.anim && sk.animBox) {
        float bx = (float)sk.boxFromX + ((float)sk.boxToX - (float)sk.boxFromX) * e;
        float by = (float)sk.boxFromY + ((float)sk.boxToY - (float)sk.boxFromY) * e;
        bool onGoal = (sk.grid[sk.boxToY][sk.boxToX] == 4);
        drawSokobanCrate(_g, ox + (int)roundf(bx * cs), oy + (int)roundf(by * cs), cs, onGoal);
    }

    // Smoothly gliding shaded player with directional eyes
    float fpx = (float)sk.fromPx + ((float)sk.px - (float)sk.fromPx) * e;
    float fpy = (float)sk.fromPy + ((float)sk.py - (float)sk.fromPy) * e;
    int px = ox + (int)roundf(fpx * cs) + cs / 2;
    int py = oy + (int)roundf(fpy * cs) + cs / 2;
    int pr = max(5, cs / 2 - 3);
    _g->fillCircle(px, py + 1, pr + 1, blend565(G_CYAN, G_BG, 140));
    _g->fillCircle(px, py, pr, G_CYAN);
    _g->fillCircle(px - 2, py - 2, max(1, pr / 3), blend565(G_CYAN, G_WHITE, 140));
    int ex1 = px + sk.faceDx * 2 + (sk.faceDy != 0 ? -2 : 0);
    int ey1 = py + sk.faceDy * 2 + (sk.faceDx != 0 ? -2 : 0);
    int ex2 = px + sk.faceDx * 2 + (sk.faceDy != 0 ? 2 : 0);
    int ey2 = py + sk.faceDy * 2 + (sk.faceDx != 0 ? 2 : 0);
    _g->fillCircle(ex1, ey1, 1, G_BG);
    _g->fillCircle(ex2, ey2, 1, G_BG);

    char info[48];
    snprintf(info, sizeof(info), "Màn %u/%d · Bước: %u · OK: Đi lại", (unsigned)(sk.level + 1), SK_LEVEL_CNT, (unsigned)sk.moves);
    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_SUB, G_BG);
    _g->drawString(info, TFT_WIDTH / 2, 228);

    if (sk.levelWon) {
        char ln1[32];
        snprintf(ln1, sizeof(ln1), "Hoàn thành trong %u bước", (unsigned)sk.moves);
        drawOverlayBox("Qua màn!", ln1, "OK: Màn tiếp · Back: Thoát");
    }
}

// ============================================================================
// GAME 10: CARO AI 9x9 (Cờ Caro AI — Gomoku 5 quân · Bàn gỗ 3D)
// ============================================================================
static bool crCheckWinAt(const uint8_t board[9][9], int r, int c, uint8_t who, int8_t outR[5], int8_t outC[5]) {
    static const int DR[4] = {0, 1, 1, 1};
    static const int DC[4] = {1, 0, 1, -1};
    for (int d = 0; d < 4; ++d) {
        int cnt = 1;
        outR[0] = r; outC[0] = c;
        for (int s = 1; s <= 4; ++s) {
            int nr = r + DR[d] * s, nc = c + DC[d] * s;
            if (nr < 0 || nr >= 9 || nc < 0 || nc >= 9 || board[nr][nc] != who) break;
            if (cnt < 5) { outR[cnt] = nr; outC[cnt] = nc; }
            cnt++;
        }
        for (int s = 1; s <= 4; ++s) {
            int nr = r - DR[d] * s, nc = c - DC[d] * s;
            if (nr < 0 || nr >= 9 || nc < 0 || nc >= 9 || board[nr][nc] != who) break;
            if (cnt < 5) { outR[cnt] = nr; outC[cnt] = nc; }
            cnt++;
        }
        if (cnt >= 5) return true;
    }
    return false;
}

static int crEvalLine(const uint8_t board[9][9], int r, int c, uint8_t who) {
    static const int DR[4] = {0, 1, 1, 1};
    static const int DC[4] = {1, 0, 1, -1};
    int score = 0;
    for (int d = 0; d < 4; ++d) {
        int cnt = 1, open = 0;
        for (int sign : {-1, 1}) {
            for (int s = 1; s <= 4; ++s) {
                int nr = r + DR[d] * s * sign, nc = c + DC[d] * s * sign;
                if (nr < 0 || nr >= 9 || nc < 0 || nc >= 9) break;
                if (board[nr][nc] == who) cnt++;
                else {
                    if (board[nr][nc] == 0) open++;
                    break;
                }
            }
        }
        if (cnt >= 5) score += 100000;
        else if (cnt == 4) score += (open == 2) ? 16000 : ((open == 1) ? 2500 : 0);
        else if (cnt == 3) score += (open == 2) ? 1800 : ((open == 1) ? 220 : 0);
        else if (cnt == 2) score += (open == 2) ? 140 : 25;
        else if (cnt == 1) score += open * 6;
    }
    return score;
}

static bool gGlideCursor(float& visR, float& visC, int targetR, int targetC, float dt) {
    bool moved = false;
    float dr = (float)targetR - visR;
    float dc = (float)targetC - visC;
    if (fabsf(dr) > 2.5f) { visR = (float)targetR; moved = true; }
    else if (fabsf(dr) > 0.02f) { visR += dr * min(1.0f, dt * 26.0f); moved = true; }
    else visR = (float)targetR;
    if (fabsf(dc) > 2.5f) { visC = (float)targetC; moved = true; }
    else if (fabsf(dc) > 0.02f) { visC += dc * min(1.0f, dt * 26.0f); moved = true; }
    else visC = (float)targetC;
    return moved;
}

void MiniGames::caroReset() {
    uint32_t keepScore = _score;
    memset(&_ex.cr, 0, sizeof(_ex.cr));
    _score = keepScore;
    _paused = false;
    _gameOver = false;
    _ex.cr.curR = 4;
    _ex.cr.curC = 4;
    _ex.cr.visR = 4.0f;
    _ex.cr.visC = 4.0f;
    _ex.cr.lastR = -1;
    _ex.cr.lastC = -1;
    _ex.cr.lastCurMs = millis();
}

void MiniGames::caroInput(BtnEvent ev, bool isRepeat) {
    auto& cr = _ex.cr;
    if (ev == BtnEvent::OK) {
        if (isRepeat) return;
        if (cr.winState != 0) {
            if (cr.winState != 1) _score = 0;
            caroReset();
            caroDraw();
            if (_present) _present();
            return;
        }
        if (cr.aiPending || cr.board[cr.curR][cr.curC] != 0) return;

        cr.board[cr.curR][cr.curC] = 1;
        cr.lastR = cr.curR; cr.lastC = cr.curC;
        cr.lastPlaceMs = millis();
        if (crCheckWinAt(cr.board, cr.curR, cr.curC, 1, cr.winR, cr.winC)) {
            cr.winState = 1;
            _score += 10;
            saveBestScore(GameId::CARO, _score);
        } else {
            bool full = true;
            for (int r = 0; r < 9 && full; ++r)
                for (int c = 0; c < 9; ++c)
                    if (cr.board[r][c] == 0) { full = false; break; }
            if (full) {
                cr.winState = 3;
            } else {
                cr.aiPending = true;
                cr.aiAtMs = millis() + 180UL;
            }
        }
        caroDraw();
        if (_present) _present();
        return;
    }

    if (cr.winState != 0) return;
    if (ev == BtnEvent::UP)         cr.curR = (cr.curR + 8) % 9;
    else if (ev == BtnEvent::DOWN)  cr.curR = (cr.curR + 1) % 9;
    else if (ev == BtnEvent::LEFT)  cr.curC = (cr.curC + 8) % 9;
    else if (ev == BtnEvent::RIGHT) cr.curC = (cr.curC + 1) % 9;
    else return;
    cr.lastCurMs = millis();
    caroDraw();
    if (_present) _present();
}

void MiniGames::caroTick(uint32_t now) {
    auto& cr = _ex.cr;
    if (cr.aiPending && (int32_t)(now - cr.aiAtMs) >= 0) {
        cr.aiPending = false;

        int bestR = -1, bestC = -1, bestVal = -1;
        for (int r = 0; r < 9; ++r) {
            for (int c = 0; c < 9; ++c) {
                if (cr.board[r][c] != 0) continue;
                int atk = crEvalLine(cr.board, r, c, 2);
                int def = crEvalLine(cr.board, r, c, 1);
                int ctr = 8 - (abs(r - 4) + abs(c - 4));
                int val = atk * 11 / 10 + def + ctr;
                if (val > bestVal) { bestVal = val; bestR = r; bestC = c; }
            }
        }
        if (bestR >= 0) {
            cr.board[bestR][bestC] = 2;
            cr.lastR = bestR; cr.lastC = bestC;
            cr.lastPlaceMs = now;
            if (crCheckWinAt(cr.board, bestR, bestC, 2, cr.winR, cr.winC)) {
                cr.winState = 2;
            } else {
                bool full = true;
                for (int r = 0; r < 9 && full; ++r)
                    for (int c = 0; c < 9; ++c)
                        if (cr.board[r][c] == 0) { full = false; break; }
                if (full) cr.winState = 3;
            }
        }
        caroDraw();
        if (_present) _present();
        return;
    }

    bool cursorActive = (fabsf(cr.visR - cr.curR) > 0.02f || fabsf(cr.visC - cr.curC) > 0.02f);
    bool animating = (cr.lastPlaceMs != 0 && (now - cr.lastPlaceMs) < 160UL) || (cr.winState != 0) || cursorActive;
    if (animating && (now - _lastTickMs >= 14)) {
        float dt = min(0.04f, (float)(now - cr.lastCurMs) / 1000.0f);
        cr.lastCurMs = now;
        _lastTickMs = now;
        gGlideCursor(cr.visR, cr.visC, cr.curR, cr.curC, dt);
        caroDraw();
        if (_present) _present();
    } else if (!cursorActive) {
        cr.lastCurMs = now;
    }
}

void MiniGames::caroDraw() {
    const auto& cr = _ex.cr;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Cờ Caro 9x9", _score, getBestScore(GameId::CARO));

    const int cs = 22;
    const int ox = (TFT_WIDTH - 9 * cs) / 2; // 61
    const int oy = 32;

    // Warm bamboo/oak board with 3D beveled frame
    constexpr uint16_t WOOD_BG = 0xD52B; // #D4A458
    constexpr uint16_t WOOD_LN = 0x8B64; // #8A6C20
    drawBevelRect(_g, ox - 5, oy - 5, 9 * cs + 10, 9 * cs + 10, 0x7262, 6);
    _g->fillRect(ox, oy, 9 * cs, 9 * cs, WOOD_BG);

    float popScale = 1.0f;
    if (cr.lastPlaceMs != 0 && (now - cr.lastPlaceMs) < 130UL) {
        float t = (float)(now - cr.lastPlaceMs) / 130.0f;
        popScale = 0.45f + 0.55f * (1.0f - (1.0f - t) * (1.0f - t));
    }

    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            int x = ox + c * cs;
            int y = oy + r * cs;
            bool isLast = (r == cr.lastR && c == cr.lastC);
            bool isCur  = (r == cr.curR  && c == cr.curC && cr.winState == 0);
            _g->drawRect(x, y, cs, cs, WOOD_LN);
            if (isLast) _g->fillRect(x + 1, y + 1, cs - 2, cs - 2, 0xEDD1);

            // Traditional hoshi star points
            if ((r == 2 || r == 6) && (c == 2 || c == 6)) {
                _g->fillCircle(x + cs / 2, y + cs / 2, 2, WOOD_LN);
            } else if (r == 4 && c == 4) {
                _g->fillCircle(x + cs / 2, y + cs / 2, 2, WOOD_LN);
            }

            float sc = isLast ? popScale : 1.0f;
            int cx = x + cs / 2, cy = y + cs / 2;
            if (cr.board[r][c] == 1) {
                int arm = max<int>(3, (int)roundf(6.0f * sc));
                _g->drawLine(cx - arm + 1, cy - arm + 1, cx + arm + 1, cy + arm + 1, WOOD_LN);
                _g->drawLine(cx + arm + 1, cy - arm + 1, cx - arm + 1, cy + arm + 1, WOOD_LN);
                _g->drawLine(cx - arm, cy - arm, cx + arm, cy + arm, G_ACC);
                _g->drawLine(cx - arm + 1, cy - arm, cx + arm + 1, cy + arm, G_ACC);
                _g->drawLine(cx + arm, cy - arm, cx - arm, cy + arm, G_ACC);
                _g->drawLine(cx + arm - 1, cy - arm, cx - arm - 1, cy + arm, G_ACC);
            } else if (cr.board[r][c] == 2) {
                int rad = max<int>(3, (int)roundf(7.0f * sc));
                _g->fillCircle(cx + 1, cy + 1, rad, WOOD_LN);
                _g->fillCircle(cx, cy, rad, G_BG);
                _g->drawCircle(cx, cy, rad, G_BLUE);
                _g->fillCircle(cx - 2, cy - 2, max<int>(1, rad / 3), G_CYAN);
            }
        }
    }

    if (cr.winState == 0) {
        // Smoothly gliding crisp corner brackets on cursor
        int x = ox + (int)roundf(cr.visC * cs);
        int y = oy + (int)roundf(cr.visR * cs);
        _g->drawFastHLine(x + 1, y + 1, 6, G_CYAN);
        _g->drawFastVLine(x + 1, y + 1, 6, G_CYAN);
        _g->drawFastHLine(x + cs - 7, y + 1, 6, G_CYAN);
        _g->drawFastVLine(x + cs - 2, y + 1, 6, G_CYAN);
        _g->drawFastHLine(x + 1, y + cs - 2, 6, G_CYAN);
        _g->drawFastVLine(x + 1, y + cs - 7, 6, G_CYAN);
        _g->drawFastHLine(x + cs - 7, y + cs - 2, 6, G_CYAN);
        _g->drawFastVLine(x + cs - 2, y + cs - 7, 6, G_CYAN);
    }

    if (cr.winState == 1 || cr.winState == 2) {
        uint16_t wcol = ((now / 180) & 1) ? G_GREEN : G_GOLD;
        int minIdx = 0, maxIdx = 0;
        for (int i = 0; i < 5; ++i) {
            int keyI = cr.winR[i] * 16 + cr.winC[i];
            if (keyI < cr.winR[minIdx] * 16 + cr.winC[minIdx]) minIdx = i;
            if (keyI > cr.winR[maxIdx] * 16 + cr.winC[maxIdx]) maxIdx = i;
            int x = ox + cr.winC[i] * cs, y = oy + cr.winR[i] * cs;
            _g->drawRect(x + 1, y + 1, cs - 2, cs - 2, wcol);
        }
        int x0 = ox + cr.winC[minIdx] * cs + cs / 2;
        int y0 = oy + cr.winR[minIdx] * cs + cs / 2;
        int x1 = ox + cr.winC[maxIdx] * cs + cs / 2;
        int y1 = oy + cr.winR[maxIdx] * cs + cs / 2;
        for (int d = -1; d <= 1; ++d) {
            _g->drawLine(x0 + d, y0, x1 + d, y1, wcol);
            _g->drawLine(x0, y0 + d, x1, y1 + d, wcol);
        }
    }

    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    if (cr.winState == 1)      drawOverlayBox("Bạn thắng!", "Chuỗi thắng +10 điểm", "OK: Ván mới · Back: Thoát");
    else if (cr.winState == 2) drawOverlayBox("AI thắng!", "Thử lại ván mới nhé", "OK: Ván mới · Back: Thoát");
    else if (cr.winState == 3) drawOverlayBox("Hòa cờ!", "Bàn cờ đã đầy", "OK: Ván mới · Back: Thoát");
    else {
        _g->setTextColor(G_DIM, G_BG);
        _g->drawString(cr.aiPending ? "AI đang suy nghĩ..." : "Bạn (X) vs AI (O) · OK đánh cờ", TFT_WIDTH / 2, 232);
    }
}

// ============================================================================
// GAME 11: MEMORY MATCH (Lật thẻ tìm cặp 4x4 · 3D Flip + Sparkle)
// ============================================================================
void MiniGames::memoryStartStage(uint8_t stg) {
    memset(&_ex.mm, 0, sizeof(_ex.mm));
    auto& mm = _ex.mm;
    mm.stage = stg;
    mm.firstIdx = -1;
    mm.secondIdx = -1;
    mm.visR = 0.0f;
    mm.visC = 0.0f;
    mm.lastCurMs = millis();
    for (int i = 0; i < 16; ++i) mm.cards[i] = (uint8_t)(i / 2);
    for (int i = 15; i > 0; --i) {
        int j = (int)random(0, i + 1);
        uint8_t t = mm.cards[i]; mm.cards[i] = mm.cards[j]; mm.cards[j] = t;
    }
}

void MiniGames::memoryReset() {
    _score = 0;
    _paused = false;
    _gameOver = false;
    memoryStartStage(1);
}

void MiniGames::memoryInput(BtnEvent ev, bool isRepeat) {
    auto& mm = _ex.mm;
    const int cw = 64, ch = 41, gap = 6;
    const int ox = (TFT_WIDTH - (4 * cw + 3 * gap)) / 2;
    const int oy = 33;

    if (ev == BtnEvent::OK) {
        if (isRepeat) return;
        if (mm.stageWon) {
            uint8_t nextStg = mm.stage + 1;
            memoryStartStage(nextStg);
            memoryDraw();
            if (_present) _present();
            return;
        }
        uint32_t now = millis();
        if (mm.waitingFlip) {
            mm.state[mm.firstIdx] = 0;
            mm.state[mm.secondIdx] = 0;
            mm.flipT0[mm.firstIdx] = now; mm.flipToFace[mm.firstIdx] = false;
            mm.flipT0[mm.secondIdx] = now; mm.flipToFace[mm.secondIdx] = false;
            mm.firstIdx = mm.secondIdx = -1;
            mm.waitingFlip = false;
        }
        if (mm.state[mm.cur] != 0) return;

        mm.state[mm.cur] = 1;
        mm.flipT0[mm.cur] = now;
        mm.flipToFace[mm.cur] = true;
        if (mm.firstIdx < 0) {
            mm.firstIdx = mm.cur;
        } else {
            mm.secondIdx = mm.cur;
            mm.moves++;
            if (mm.cards[mm.firstIdx] == mm.cards[mm.secondIdx]) {
                mm.state[mm.firstIdx] = 2;
                mm.state[mm.secondIdx] = 2;
                for (int idx : {mm.firstIdx, mm.secondIdx}) {
                    int r = idx / 4, c = idx % 4;
                    float cx = ox + c * (cw + gap) + cw * 0.5f;
                    float cy = oy + r * (ch + gap) + ch * 0.5f;
                    spawnFxBurst(mm.fx, 12, 6, cx, cy, G_GOLD, 20, 35.0f, 95.0f);
                }
                mm.firstIdx = mm.secondIdx = -1;
                mm.matchedPairs++;
                _score += 20;
                if (mm.matchedPairs >= 8) {
                    uint32_t bonus = (mm.moves < 24) ? (uint32_t)(24 - mm.moves) * 10 : 10;
                    _score += bonus;
                    mm.stageWon = true;
                }
                saveBestScore(GameId::MEMORY, _score);
            } else {
                mm.waitingFlip = true;
                mm.flipUntilMs = now + 650UL;
            }
        }
        memoryDraw();
        if (_present) _present();
        return;
    }

    if (mm.stageWon) return;
    int r = mm.cur / 4, c = mm.cur % 4;
    if (ev == BtnEvent::UP)         r = (r + 3) % 4;
    else if (ev == BtnEvent::DOWN)  r = (r + 1) % 4;
    else if (ev == BtnEvent::LEFT)  c = (c + 3) % 4;
    else if (ev == BtnEvent::RIGHT) c = (c + 1) % 4;
    else return;
    mm.cur = (int8_t)(r * 4 + c);
    mm.lastCurMs = millis();
    memoryDraw();
    if (_present) _present();
}

void MiniGames::memoryTick(uint32_t now) {
    auto& mm = _ex.mm;
    if (mm.waitingFlip && (int32_t)(now - mm.flipUntilMs) >= 0) {
        mm.waitingFlip = false;
        mm.state[mm.firstIdx] = 0;
        mm.state[mm.secondIdx] = 0;
        mm.flipT0[mm.firstIdx] = now; mm.flipToFace[mm.firstIdx] = false;
        mm.flipT0[mm.secondIdx] = now; mm.flipToFace[mm.secondIdx] = false;
        mm.firstIdx = mm.secondIdx = -1;
        memoryDraw();
        if (_present) _present();
        return;
    }

    bool cursorActive = (fabsf(mm.visR - (float)(mm.cur / 4)) > 0.02f || fabsf(mm.visC - (float)(mm.cur % 4)) > 0.02f);
    bool active = hasActiveFx(mm.fx, 12) || cursorActive;
    for (int i = 0; !active && i < 16; ++i) {
        if (mm.flipT0[i] != 0 && (now - mm.flipT0[i]) < 170UL) active = true;
    }
    if (active && (now - _lastTickMs >= 14)) {
        float dt = min(0.04f, (float)(now - mm.lastCurMs) / 1000.0f);
        mm.lastCurMs = now;
        _lastTickMs = now;
        gGlideCursor(mm.visR, mm.visC, mm.cur / 4, mm.cur % 4, dt);
        stepFx(mm.fx, 12, dt, 110.0f);
        memoryDraw();
        if (_present) _present();
    } else if (!cursorActive) {
        mm.lastCurMs = now;
    }
}

static void drawMemorySymbol(lgfx::LGFXBase* g, uint8_t sym, int cx, int cy) {
    static const uint16_t COLS[8] = {G_ACC, G_GOLD, G_GREEN, G_CYAN, G_PURPLE, G_ORANGE, G_PINK, G_BLUE};
    uint16_t col = COLS[sym & 7];
    uint16_t hi = MiniGames::blend565(col, G_WHITE, 130);
    switch (sym & 7) {
        case 0:
            g->fillCircle(cx, cy, 10, col);
            g->fillCircle(cx - 3, cy - 3, 3, hi);
            break;
        case 1:
            g->fillTriangle(cx, cy - 11, cx - 10, cy + 9, cx + 10, cy + 9, col);
            g->fillTriangle(cx, cy - 6, cx - 4, cy + 4, cx + 4, cy + 4, hi);
            break;
        case 2:
            MiniGames::drawBevelRect(g, cx - 9, cy - 9, 18, 18, col, 3);
            break;
        case 3:
            g->fillTriangle(cx, cy - 11, cx - 10, cy, cx + 10, cy, col);
            g->fillTriangle(cx, cy + 11, cx - 10, cy, cx + 10, cy, MiniGames::blend565(col, G_BG, 50));
            break;
        case 4:
            g->fillRoundRect(cx - 3, cy - 10, 6, 20, 2, col);
            g->fillRoundRect(cx - 10, cy - 3, 20, 6, 2, col);
            break;
        case 5:
            g->drawCircle(cx, cy, 10, col);
            g->drawCircle(cx, cy, 9, col);
            g->fillCircle(cx, cy, 4, hi);
            break;
        case 6:
            g->fillCircle(cx - 4, cy - 3, 5, col);
            g->fillCircle(cx + 4, cy - 3, 5, col);
            g->fillTriangle(cx - 9, cy - 1, cx + 9, cy - 1, cx, cy + 10, col);
            g->fillCircle(cx - 5, cy - 4, 1, hi);
            break;
        default:
            g->fillTriangle(cx, cy - 11, cx - 8, cy + 6, cx + 8, cy + 6, col);
            g->fillTriangle(cx, cy + 11, cx - 8, cy - 6, cx + 8, cy - 6, col);
            g->fillCircle(cx, cy, 3, hi);
            break;
    }
}

void MiniGames::memoryDraw() {
    const auto& mm = _ex.mm;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Lật thẻ nhớ", _score, getBestScore(GameId::MEMORY));

    const int cw = 64, ch = 41, gap = 6;
    const int ox = (TFT_WIDTH - (4 * cw + 3 * gap)) / 2;
    const int oy = 33;

    for (int i = 0; i < 16; ++i) {
        int r = i / 4, c = i % 4;
        int x = ox + c * (cw + gap);
        int y = oy + r * (ch + gap);
        bool sel = (i == mm.cur);
        uint8_t st = mm.state[i];

        bool flipping = (mm.flipT0[i] != 0 && (now - mm.flipT0[i]) < 160UL);
        int drawW = cw;
        int drawX = x;
        bool showFace = (st != 0);
        if (flipping) {
            float p = (float)(now - mm.flipT0[i]) / 160.0f;
            drawW = max<int>(3, (int)roundf((float)cw * fabsf(1.0f - 2.0f * p)));
            drawX = x + (cw - drawW) / 2;
            showFace = (p < 0.5f) ? !mm.flipToFace[i] : mm.flipToFace[i];
        }

        if (!showFace) {
            drawBevelRect(_g, drawX, y, drawW, ch, G_PANEL, 6);
            if (drawW >= 24) {
                _g->drawRoundRect(drawX + 4, y + 4, drawW - 8, ch - 8, 4, G_LINE);
                int cx = drawX + drawW / 2, cy = y + ch / 2;
                _g->drawLine(cx, cy - 7, cx + 8, cy, G_BLUE);
                _g->drawLine(cx + 8, cy, cx, cy + 7, G_BLUE);
                _g->drawLine(cx, cy + 7, cx - 8, cy, G_BLUE);
                _g->drawLine(cx - 8, cy, cx, cy - 7, G_BLUE);
                _g->fillCircle(cx, cy, 2, G_GOLD);
            }
        } else {
            uint16_t bg = (st == 2) ? blend565(G_BG, G_GREEN, 28) : G_SEL;
            uint16_t bd = (st == 2) ? G_GREEN : (sel ? G_CYAN : G_ACC);
            _g->fillRoundRect(drawX + 2, y + 2, drawW, ch, 7, 0x0000);
            drawBevelRect(_g, drawX, y, drawW, ch, bg, 6);
            _g->drawRoundRect(drawX, y, drawW, ch, 6, bd);
            if (drawW >= 28) {
                drawMemorySymbol(_g, mm.cards[i], drawX + drawW / 2, y + ch / 2);
            }
        }
    }

    // Smoothly gliding cyan cursor frame
    int cx = ox + (int)roundf(mm.visC * (cw + gap));
    int cy = oy + (int)roundf(mm.visR * (ch + gap));
    _g->drawRoundRect(cx - 1, cy - 1, cw + 2, ch + 2, 8, G_CYAN);
    _g->drawRoundRect(cx - 2, cy - 2, cw + 4, ch + 4, 9, blend565(G_BG, G_CYAN, 140));

    for (int i = 0; i < 12; ++i) {
        if (mm.fx[i].life > 0) _g->fillCircle((int)mm.fx[i].x, (int)mm.fx[i].y, 2, mm.fx[i].col);
    }

    char info[48];
    snprintf(info, sizeof(info), "Màn %u · Cặp: %u/8 · Lượt: %u", (unsigned)mm.stage, (unsigned)mm.matchedPairs, (unsigned)mm.moves);
    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_SUB, G_BG);
    _g->drawString(info, TFT_WIDTH / 2, 228);

    if (mm.stageWon) {
        char ln1[32];
        snprintf(ln1, sizeof(ln1), "Hoàn thành trong %u lượt!", (unsigned)mm.moves);
        drawOverlayBox("Thắng màn!", ln1, "OK: Màn tiếp · Back: Thoát");
    }
}

// ============================================================================
// GAME 12: MINESWEEPER 12x8 (Dò mìn — 3D Bevel + Wave Reveal)
// ============================================================================
void MiniGames::minesReset() {
    _score = 0;
    minesLoadLevel(1);
}

void MiniGames::minesLoadLevel(uint8_t lvl) {
    memset(&_ex.ms, 0, sizeof(_ex.ms));
    auto& ms = _ex.ms;
    ms.level = lvl;
    ms.minesTotal = min<uint8_t>(24, 10 + (lvl - 1) * 2);
    ms.curR = 3; ms.curC = 5;
    ms.visR = 3.0f; ms.visC = 5.0f;
    ms.lastCurMs = millis();
    _paused = false;
    _gameOver = false;
}

void MiniGames::minesGenerate(int8_t safeR, int8_t safeC) {
    auto& ms = _ex.ms;
    uint8_t placed = 0;
    while (placed < ms.minesTotal) {
        int r = (int)random(0, 8);
        int c = (int)random(0, 12);
        if (abs(r - safeR) <= 1 && abs(c - safeC) <= 1) continue;
        if (ms.grid[r][c] & 0x80) continue;
        ms.grid[r][c] |= 0x80;
        placed++;
    }
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 12; ++c) {
            if (ms.grid[r][c] & 0x80) continue;
            uint8_t cnt = 0;
            for (int dr = -1; dr <= 1; ++dr) {
                for (int dc = -1; dc <= 1; ++dc) {
                    int nr = r + dr, nc = c + dc;
                    if (nr >= 0 && nr < 8 && nc >= 0 && nc < 12 && (ms.grid[nr][nc] & 0x80)) cnt++;
                }
            }
            ms.grid[r][c] = (ms.grid[r][c] & 0xF0) | (cnt & 0x0F);
        }
    }
    ms.generated = true;
}

void MiniGames::minesFlood(int8_t startR, int8_t startC) {
    auto& ms = _ex.ms;
    uint8_t qR[96], qC[96];
    int head = 0, tail = 0;
    qR[tail] = (uint8_t)startR;
    qC[tail] = (uint8_t)startC;
    tail++;
    ms.revT0 = millis();
    ms.revOriginR = startR;
    ms.revOriginC = startC;

    while (head < tail) {
        int r = qR[head], c = qC[head];
        head++;
        uint8_t cell = ms.grid[r][c];
        if ((cell & 0x10) || (cell & 0x20) || (cell & 0x80)) continue;
        ms.grid[r][c] |= 0x10;
        ms.revealedCnt++;
        _score += 2;
        if ((cell & 0x0F) == 0) {
            for (int dr = -1; dr <= 1; ++dr) {
                for (int dc = -1; dc <= 1; ++dc) {
                    int nr = r + dr, nc = c + dc;
                    if (nr >= 0 && nr < 8 && nc >= 0 && nc < 12) {
                        uint8_t nb = ms.grid[nr][nc];
                        if (!(nb & 0x10) && !(nb & 0x20) && !(nb & 0x80) && tail < 96) {
                            qR[tail] = (uint8_t)nr; qC[tail] = (uint8_t)nc; tail++;
                        }
                    }
                }
            }
        }
    }
}

static void msToggleFlag(MiniGames::MinesState& ms, int8_t r, int8_t c) {
    if (ms.grid[r][c] & 0x10) return;
    if (ms.grid[r][c] & 0x20) {
        ms.grid[r][c] &= ~0x20;
        if (ms.flagsUsed > 0) ms.flagsUsed--;
    } else {
        ms.grid[r][c] |= 0x20;
        ms.flagsUsed++;
    }
}

void MiniGames::minesInput(BtnEvent ev, bool isRepeat) {
    auto& ms = _ex.ms;
    auto doOpen = [&](int8_t r, int8_t c) {
        uint8_t cell = ms.grid[r][c];
        if ((cell & 0x10) || (cell & 0x20)) return;
        if (!ms.generated) minesGenerate(r, c);
        if (ms.grid[r][c] & 0x80) {
            _gameOver = true;
            for (int rr = 0; rr < 8; ++rr)
                for (int cc = 0; cc < 12; ++cc)
                    if (ms.grid[rr][cc] & 0x80) ms.grid[rr][cc] |= 0x10;
            saveBestScore(GameId::MINES, _score);
        } else {
            minesFlood(r, c);
            if (ms.revealedCnt >= (uint16_t)(96 - ms.minesTotal)) {
                ms.won = true;
                _score += 50;
            }
            saveBestScore(GameId::MINES, _score);
        }
    };

    if (ev == BtnEvent::OK) {
        if (isRepeat) return;
        if (ms.won) { minesLoadLevel(ms.level + 1); minesDraw(); if (_present) _present(); return; }
        if (_gameOver) { minesReset(); minesDraw(); if (_present) _present(); return; }

        if (ms.inModeBar) {
            ms.flagMode = !ms.flagMode;
            minesDraw();
            if (_present) _present();
            return;
        }
        if (ms.flagMode) {
            msToggleFlag(ms, ms.curR, ms.curC);
            minesDraw();
            if (_present) _present();
            return;
        }
        uint32_t now = millis();
        if (ms.okPending && ms.okPendingR == ms.curR && ms.okPendingC == ms.curC && (now - ms.okPendingMs) <= 280UL) {
            ms.okPending = false;
            msToggleFlag(ms, ms.curR, ms.curC);
            minesDraw();
            if (_present) _present();
        } else if (ms.grid[ms.curR][ms.curC] & 0x20) {
            msToggleFlag(ms, ms.curR, ms.curC);
            minesDraw();
            if (_present) _present();
        } else if (ms.grid[ms.curR][ms.curC] & 0x10) {
            return;
        } else {
            ms.okPending = true;
            ms.okPendingMs = now;
            ms.okPendingR = ms.curR;
            ms.okPendingC = ms.curC;
        }
        return;
    }

    if (ms.won || _gameOver) return;
    if (ms.okPending) {
        ms.okPending = false;
        doOpen(ms.okPendingR, ms.okPendingC);
        if (ms.won || _gameOver) {
            minesDraw();
            if (_present) _present();
            return;
        }
    }

    if (ev == BtnEvent::UP) {
        if (ms.inModeBar) { ms.inModeBar = false; ms.curR = 7; }
        else if (ms.curR == 0) ms.inModeBar = true;
        else ms.curR--;
    } else if (ev == BtnEvent::DOWN) {
        if (ms.inModeBar) { ms.inModeBar = false; ms.curR = 0; }
        else if (ms.curR == 7) ms.inModeBar = true;
        else ms.curR++;
    } else if (ev == BtnEvent::LEFT) {
        if (ms.inModeBar) ms.flagMode = !ms.flagMode;
        else ms.curC = (ms.curC + 11) % 12;
    } else if (ev == BtnEvent::RIGHT) {
        if (ms.inModeBar) ms.flagMode = !ms.flagMode;
        else ms.curC = (ms.curC + 1) % 12;
    } else return;

    ms.lastCurMs = millis();
    minesDraw();
    if (_present) _present();
}

void MiniGames::minesTick(uint32_t now) {
    auto& ms = _ex.ms;
    if (ms.okPending && (now - ms.okPendingMs) >= 280UL) {
        ms.okPending = false;
        int8_t r = ms.okPendingR, c = ms.okPendingC;
        if (!(ms.grid[r][c] & 0x10) && !(ms.grid[r][c] & 0x20)) {
            if (!ms.generated) minesGenerate(r, c);
            if (ms.grid[r][c] & 0x80) {
                _gameOver = true;
                for (int rr = 0; rr < 8; ++rr)
                    for (int cc = 0; cc < 12; ++cc)
                        if (ms.grid[rr][cc] & 0x80) ms.grid[rr][cc] |= 0x10;
                saveBestScore(GameId::MINES, _score);
            } else {
                minesFlood(r, c);
                if (ms.revealedCnt >= (uint16_t)(96 - ms.minesTotal)) {
                    ms.won = true;
                    _score += 50;
                }
                saveBestScore(GameId::MINES, _score);
            }
        }
        minesDraw();
        if (_present) _present();
        return;
    }

    bool cursorActive = !ms.inModeBar && (fabsf(ms.visR - ms.curR) > 0.02f || fabsf(ms.visC - ms.curC) > 0.02f);
    if (((ms.revT0 != 0 && (now - ms.revT0) < 220UL) || cursorActive) && (now - _lastTickMs >= 14)) {
        float dt = min(0.04f, (float)(now - ms.lastCurMs) / 1000.0f);
        ms.lastCurMs = now;
        _lastTickMs = now;
        gGlideCursor(ms.visR, ms.visC, ms.curR, ms.curC, dt);
        minesDraw();
        if (_present) _present();
    } else if (!cursorActive) {
        ms.lastCurMs = now;
    }
}

void MiniGames::minesDraw() {
    const auto& ms = _ex.ms;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Dò mìn", _score, getBestScore(GameId::MINES));

    // Top 3D beveled mode toggle bar (y=30..50)
    drawBevelRect(_g, 40, 31, 108, 20, !ms.flagMode ? G_BLUE : G_PANEL, 6);
    drawBevelRect(_g, 172, 31, 108, 20, ms.flagMode ? G_ACC : G_PANEL, 6);
    if (ms.inModeBar) {
        int bx = ms.flagMode ? 171 : 39;
        _g->drawRoundRect(bx, 30, 110, 22, 6, G_CYAN);
    }
    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(!ms.flagMode ? G_WHITE : G_DIM, !ms.flagMode ? G_BLUE : G_PANEL);
    _g->drawString("Chế độ: ĐÀO", 94, 41);
    _g->setTextColor(ms.flagMode ? G_WHITE : G_DIM, ms.flagMode ? G_ACC : G_PANEL);
    char fb[20];
    snprintf(fb, sizeof(fb), "CỜ (%u/%u)", (unsigned)ms.flagsUsed, (unsigned)ms.minesTotal);
    _g->drawString(fb, 226, 41);

    static const uint16_t NUM_COLS[9] = {G_DIM, G_CYAN, G_GREEN, G_ACC, G_PURPLE, G_ORANGE, G_BLUE, G_GOLD, G_WHITE};
    const int cs = 20, ox = (TFT_WIDTH - 12 * cs) / 2, oy = 56;
    _g->drawRect(ox - 2, oy - 2, 12 * cs + 4, 8 * cs + 4, G_LINE);

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 12; ++c) {
            int x = ox + c * cs, y = oy + r * cs;
            uint8_t cell = ms.grid[r][c];
            bool cur = (!ms.inModeBar && r == ms.curR && c == ms.curC && !_gameOver && !ms.won);

            bool showRevealed = (cell & 0x10) != 0;
            bool waveFlash = false;
            if (showRevealed && !(cell & 0x80) && ms.revT0 != 0 && (now - ms.revT0) < 220UL) {
                uint32_t dMs = (uint32_t)(abs(r - ms.revOriginR) + abs(c - ms.revOriginC)) * 14UL;
                uint32_t el = now - ms.revT0;
                if (el < dMs) showRevealed = false;
                else if (el < dMs + 55UL) waveFlash = true;
            }

            if (showRevealed) {
                if (cell & 0x80) {
                    drawBevelRect(_g, x + 1, y + 1, cs - 2, cs - 2, G_ACC, 2);
                    int mx = x + cs / 2, my = y + cs / 2;
                    _g->drawFastHLine(mx - 6, my, 13, G_BG);
                    _g->drawFastVLine(mx, my - 6, 13, G_BG);
                    _g->drawLine(mx - 4, my - 4, mx + 4, my + 4, G_BG);
                    _g->drawLine(mx + 4, my - 4, mx - 4, my + 4, G_BG);
                    _g->fillCircle(mx, my, 4, G_BG);
                    _g->drawPixel(mx - 1, my - 1, G_WHITE);
                } else {
                    uint16_t rbg = waveFlash ? blend565(G_BG, G_CYAN, 75) : G_BG;
                    _g->fillRect(x + 1, y + 1, cs - 2, cs - 2, rbg);
                    _g->drawRect(x, y, cs, cs, G_PANEL);
                    _g->drawFastHLine(x + 1, y + 1, cs - 2, 0x0000);
                    uint8_t n = cell & 0x0F;
                    if (n > 0) {
                        char nb[4];
                        snprintf(nb, sizeof(nb), "%u", (unsigned)n);
                        _g->setTextColor(NUM_COLS[n], rbg);
                        _g->drawString(nb, x + cs / 2, y + cs / 2);
                    }
                }
            } else {
                drawBevelRect(_g, x + 1, y + 1, cs - 2, cs - 2, G_SEL, 2);
                if (cell & 0x20) {
                    _g->fillTriangle(x + 6, y + 4, x + 6, y + 12, x + 15, y + 8, G_ACC);
                    _g->drawFastVLine(x + 6, y + 4, 12, G_WHITE);
                    _g->fillRect(x + 4, y + 15, 6, 2, G_SUB);
                }
            }
        }
    }

    if (!ms.inModeBar && !_gameOver && !ms.won) {
        int gx = ox + (int)roundf(ms.visC * cs);
        int gy = oy + (int)roundf(ms.visR * cs);
        _g->drawRect(gx, gy, cs, cs, G_CYAN);
        _g->drawRect(gx + 1, gy + 1, cs - 2, cs - 2, G_CYAN);
    }

    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_DIM, G_BG);
    _g->drawString("OK: Mở · 2xOK / Lên: Đổi chế độ Cờ", TFT_WIDTH / 2, 228);

    if (ms.won) {
        char ln1[32];
        snprintf(ln1, sizeof(ln1), "Qua màn %u · Điểm: %lu", (unsigned)ms.level, (unsigned long)_score);
        drawOverlayBox("Thắng rồi!", ln1, "OK: Màn tiếp · Back: Thoát");
    } else if (_gameOver) {
        char sc[32];
        snprintf(sc, sizeof(sc), "Điểm: %lu", (unsigned long)_score);
        drawOverlayBox("Trúng mìn!", sc, "OK: Chơi lại · Back: Thoát");
    }
}
