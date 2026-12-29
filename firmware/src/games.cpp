#include "games.h"
#include "config.h"
#include <Preferences.h>
#include <math.h>

// Midnight Navy & Vibrant Arcade Palette (matches DisplayUI)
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
static constexpr uint16_t G_GREEN2  = 0x1CC6; // #1E9834
static constexpr uint16_t G_BLUE    = 0x5D1F; // #5AA0FF
static constexpr uint16_t G_CYAN    = 0x4EBD; // #4CD6EC
static constexpr uint16_t G_PURPLE  = 0xA2DF; // #A45CFF
static constexpr uint16_t G_ORANGE  = 0xFCA4; // #FF9520

static const char* GAME_PREF_KEYS[(int)GameId::COUNT] = {
    "sn_best", "tt_best", "fl_best", "g2_best",
    "bk_best", "dn_best", "sp_best", "pg_best",
    "sk_best", "cr_best", "mm_best", "ms_best"
};

const char* MiniGames::getGameTitle(GameId id) {
    switch (id) {
        case GameId::SNAKE:    return "Rắn săn mồi";
        case GameId::TETRIS:   return "Xếp gạch";
        case GameId::FLAPPY:   return "Chim bay";
        case GameId::G2048:    return "2048";
        case GameId::BREAKOUT: return "Phá gạch";
        case GameId::DINO:     return "Khủng long chạy";
        case GameId::SHOOTER:  return "Bắn phi thuyền";
        case GameId::PONG:     return "Bóng bàn AI";
        case GameId::SOKOBAN:  return "Đẩy thùng";
        case GameId::CARO:     return "Cờ Caro AI";
        case GameId::MEMORY:   return "Lật thẻ nhớ";
        case GameId::MINES:    return "Dò mìn";
        default:               return "Trò chơi";
    }
}

const char* MiniGames::getGameSubtitle(GameId id) {
    switch (id) {
        case GameId::SNAKE:    return "Ăn táo ghi điểm · 60 FPS";
        case GameId::TETRIS:   return "Xếp khối cổ điển · Có bóng rơi";
        case GameId::FLAPPY:   return "Bấm Lên / OK để bay qua ống";
        case GameId::G2048:    return "Ghép số đạt mốc 2048";
        case GameId::BREAKOUT: return "Trái/Phải đỡ bóng · Phá hết gạch";
        case GameId::DINO:     return "Lên nhảy · Xuống cúi né chướng ngại";
        case GameId::SHOOTER:  return "Trái/Phải né đạn · Tự bắn nâng cấp";
        case GameId::PONG:     return "Lên/Xuống đấu vợt với AI";
        case GameId::SOKOBAN:  return "Đẩy thùng vào đích · OK: Đi lại";
        case GameId::CARO:     return "Xếp 5 quân thắng AI · Bàn 9x9";
        case GameId::MEMORY:   return "Lật mở 8 cặp hình giống nhau";
        case GameId::MINES:    return "OK mở · 2xOK hoặc Lên gắn cờ mìn";
        default:               return "";
    }
}

void MiniGames::begin(lgfx::LGFXBase* canvas, const lgfx::IFont* fontSm, const lgfx::IFont* fontLg,
                      void (*presentCb)()) {
    _g = canvas;
    _fontSm = fontSm;
    _fontLg = fontLg;
    _present = presentCb;
    loadBestScores();
}

void MiniGames::loadBestScores() {
    Preferences prefs;
    prefs.begin("ytgames", true);
    for (int i = 0; i < (int)GameId::COUNT; ++i) {
        _best[i] = prefs.getUInt(GAME_PREF_KEYS[i], 0);
    }
    prefs.end();
}

void MiniGames::saveBestScore(GameId id, uint32_t score) {
    int idx = (int)id;
    if (idx < 0 || idx >= (int)GameId::COUNT) return;
    if (score > _best[idx]) {
        _best[idx] = score;
        Preferences prefs;
        prefs.begin("ytgames", false);
        prefs.putUInt(GAME_PREF_KEYS[idx], score);
        prefs.end();
    }
}

uint32_t MiniGames::getBestScore(GameId id) const {
    int idx = (int)id;
    return (idx >= 0 && idx < (int)GameId::COUNT) ? _best[idx] : 0;
}

uint16_t MiniGames::blend565(uint16_t a, uint16_t b, uint8_t t) {
    uint16_t inv = 255 - t;
    uint16_t r = ((((a >> 11) & 31) * inv + ((b >> 11) & 31) * t + 127) / 255);
    uint16_t g = ((((a >> 5) & 63)  * inv + ((b >> 5) & 63)  * t + 127) / 255);
    uint16_t bl = (((a & 31)        * inv + (b & 31)         * t + 127) / 255);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

void MiniGames::drawBevelRect(lgfx::LGFXBase* g, int x, int y, int w, int h, uint16_t base, uint8_t r) {
    if (w <= 0 || h <= 0) return;
    if (r > 0 && w >= 6 && h >= 6) g->fillRoundRect(x, y, w, h, r, base);
    else                            g->fillRect(x, y, w, h, base);
    if (w >= 5 && h >= 5) {
        uint16_t hi = blend565(base, 0xFFFF, 105);
        uint16_t sh = blend565(base, 0x0000, 120);
        int pad = (r >= 2) ? 1 : 0;
        g->drawFastHLine(x + pad, y, w - pad * 2, hi);
        g->drawFastVLine(x, y + pad, h - pad * 2, hi);
        g->drawFastHLine(x + pad, y + h - 1, w - pad * 2, sh);
        g->drawFastVLine(x + w - 1, y + pad, h - pad * 2, sh);
        if (w >= 8 && h >= 8) {
            g->fillRect(x + 2, y + 2, 2, 1, blend565(base, 0xFFFF, 175));
        }
    }
}

void MiniGames::stepFx(FxDot* arr, int count, float dt, float grav) {
    for (int i = 0; i < count; ++i) {
        if (arr[i].life > 0) {
            arr[i].x += arr[i].vx * dt;
            arr[i].vy += grav * dt;
            arr[i].y += arr[i].vy * dt;
            arr[i].life--;
        }
    }
}

bool MiniGames::hasActiveFx(const FxDot* arr, int count) {
    for (int i = 0; i < count; ++i) {
        if (arr[i].life > 0) return true;
    }
    return false;
}

bool MiniGames::needsHighFps() const {
    if (!_running || _paused || _gameOver) return false;
    if (_game == GameId::FLAPPY || _game == GameId::SNAKE || _game == GameId::TETRIS ||
        _game == GameId::BREAKOUT || _game == GameId::DINO || _game == GameId::SHOOTER ||
        _game == GameId::PONG) {
        return true;
    }
    uint32_t now = millis();
    if (_game == GameId::G2048) {
        return _g2Sliding || (now - _g2PopT0) < 160 || (now - _g2GainT0) < 700;
    }
    if (_game == GameId::SOKOBAN) {
        return _ex.sk.anim ||
               ((Buttons::heldMask() & (BTN_HOLD_UP | BTN_HOLD_DOWN | BTN_HOLD_LEFT | BTN_HOLD_RIGHT)) != 0);
    }
    if (_game == GameId::CARO) {
        return _ex.cr.aiPending || (_ex.cr.lastPlaceMs != 0 && (now - _ex.cr.lastPlaceMs) < 160) ||
               _ex.cr.winState != 0 || fabsf(_ex.cr.visR - _ex.cr.curR) > 0.02f || fabsf(_ex.cr.visC - _ex.cr.curC) > 0.02f;
    }
    if (_game == GameId::MEMORY) {
        if (_ex.mm.waitingFlip || hasActiveFx(_ex.mm.fx, 12)) return true;
        if (fabsf(_ex.mm.visR - (float)(_ex.mm.cur / 4)) > 0.02f || fabsf(_ex.mm.visC - (float)(_ex.mm.cur % 4)) > 0.02f) return true;
        for (int i = 0; i < 16; ++i) {
            if (_ex.mm.flipT0[i] != 0 && (now - _ex.mm.flipT0[i]) < 170) return true;
        }
        return false;
    }
    if (_game == GameId::MINES) {
        bool curGlide = !_ex.ms.inModeBar && (fabsf(_ex.ms.visR - _ex.ms.curR) > 0.02f || fabsf(_ex.ms.visC - _ex.ms.curC) > 0.02f);
        return _ex.ms.okPending || (_ex.ms.revT0 != 0 && (now - _ex.ms.revT0) < 220) || curGlide;
    }
    return false;
}

void MiniGames::start(GameId id) {
    _game = id;
    _running = true;
    _paused = false;
    _gameOver = false;
    _score = 0;
    _dirty = true;
    _lastTickMs = millis();
    randomSeed(esp_random());

    switch (id) {
        case GameId::SNAKE:    snakeReset();    snakeDraw();    break;
        case GameId::TETRIS:   tetrisReset();   tetrisDraw();   break;
        case GameId::FLAPPY:   flappyReset();   flappyDraw();   break;
        case GameId::G2048:    g2048Reset();    g2048Draw();    break;
        case GameId::BREAKOUT: breakoutReset(); breakoutDraw(); break;
        case GameId::DINO:     dinoReset();     dinoDraw();     break;
        case GameId::SHOOTER:  shooterReset();  shooterDraw();  break;
        case GameId::PONG:     pongReset();     pongDraw();     break;
        case GameId::SOKOBAN:  sokobanReset();  sokobanDraw();  break;
        case GameId::CARO:     caroReset();     caroDraw();     break;
        case GameId::MEMORY:   memoryReset();   memoryDraw();   break;
        case GameId::MINES:    minesReset();    minesDraw();    break;
        default: break;
    }
    if (_present) _present();
}

void MiniGames::stop() {
    if (_running) {
        saveBestScore(_game, _score);
    }
    _running = false;
}

void MiniGames::drawTopHud(const char* title, uint32_t score, uint32_t best) {
    uint16_t topBand = blend565(G_PANEL, G_WHITE, 12);
    _g->fillRect(0, 0, TFT_WIDTH, 13, topBand);
    _g->fillRect(0, 13, TFT_WIDTH, 13, G_PANEL);
    _g->drawFastHLine(0, 26, TFT_WIDTH, G_LINE);
    _g->drawFastHLine(0, 26, 72, G_CYAN);

    _g->fillCircle(9, 13, 3, G_CYAN);
    _g->setFont(_fontSm);
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(G_WHITE, G_PANEL);
    _g->drawString(title, 16, 13);

    char sbuf[28];
    snprintf(sbuf, sizeof(sbuf), "%lu", (unsigned long)score);
    _g->fillRoundRect(138, 4, 86, 18, 5, G_SEL);
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(G_DIM, G_SEL);
    _g->drawString("Điểm", 143, 13);
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(G_GOLD, G_SEL);
    _g->drawString(sbuf, 220, 13);

    snprintf(sbuf, sizeof(sbuf), "%lu", (unsigned long)best);
    _g->fillRoundRect(228, 4, 86, 18, 5, G_BG);
    _g->drawRoundRect(228, 4, 86, 18, 5, G_LINE);
    _g->setTextDatum(ML_DATUM);
    _g->setTextColor(G_DIM, G_BG);
    _g->drawString("Cao", 233, 13);
    _g->setTextDatum(MR_DATUM);
    _g->setTextColor(G_SUB, G_BG);
    _g->drawString(sbuf, 310, 13);
}

void MiniGames::drawOverlayBox(const char* heading, const char* line1, const char* line2) {
    int w = 232, h = 108;
    int x = (TFT_WIDTH - w) / 2;
    int y = (TFT_HEIGHT - h) / 2 + 6;
    _g->fillRoundRect(x + 4, y + 5, w, h, 12, 0x0000);
    _g->drawRoundRect(x - 1, y - 1, w + 2, h + 2, 13, blend565(G_ACC, G_BG, 130));
    _g->fillRoundRect(x, y, w, h, 12, G_BG);
    _g->drawRoundRect(x, y, w, h, 12, G_ACC);
    _g->fillRect(x + 28, y + 1, w - 56, 2, G_GOLD);

    _g->setFont(_fontLg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_WHITE, G_BG);
    _g->drawString(heading, TFT_WIDTH / 2, y + 28);

    _g->setFont(_fontSm);
    _g->setTextColor(G_GOLD, G_BG);
    _g->drawString(line1, TFT_WIDTH / 2, y + 58);

    _g->setTextColor(G_SUB, G_BG);
    _g->drawString(line2, TFT_WIDTH / 2, y + 84);
}

bool MiniGames::handleButton(BtnEvent ev, bool isRepeat) {
    if (!_running) return false;
    if (ev == BtnEvent::BACK) {
        stop();
        return false;
    }

    switch (_game) {
        case GameId::SNAKE:    snakeInput(ev, isRepeat);    break;
        case GameId::TETRIS:   tetrisInput(ev, isRepeat);   break;
        case GameId::FLAPPY:   flappyInput(ev, isRepeat);   break;
        case GameId::G2048:    g2048Input(ev, isRepeat);    break;
        case GameId::BREAKOUT: breakoutInput(ev, isRepeat); break;
        case GameId::DINO:     dinoInput(ev, isRepeat);     break;
        case GameId::SHOOTER:  shooterInput(ev, isRepeat);  break;
        case GameId::PONG:     pongInput(ev, isRepeat);     break;
        case GameId::SOKOBAN:  sokobanInput(ev, isRepeat);  break;
        case GameId::CARO:     caroInput(ev, isRepeat);     break;
        case GameId::MEMORY:   memoryInput(ev, isRepeat);   break;
        case GameId::MINES:    minesInput(ev, isRepeat);    break;
        default: break;
    }
    return true;
}

void MiniGames::tick() {
    if (!_running) return;
    uint32_t now = millis();
    switch (_game) {
        case GameId::SNAKE:    snakeTick(now);    break;
        case GameId::TETRIS:   tetrisTick(now);   break;
        case GameId::FLAPPY:   flappyTick(now);   break;
        case GameId::G2048:    g2048Tick(now);    break;
        case GameId::BREAKOUT: breakoutTick(now); break;
        case GameId::DINO:     dinoTick(now);     break;
        case GameId::SHOOTER:  shooterTick(now);  break;
        case GameId::PONG:     pongTick(now);     break;
        case GameId::SOKOBAN:  sokobanTick(now);  break;
        case GameId::CARO:     caroTick(now);     break;
        case GameId::MEMORY:   memoryTick(now);   break;
        case GameId::MINES:    minesTick(now);    break;
        default: break;
    }
}

void MiniGames::redraw() {
    if (!_running) return;
    switch (_game) {
        case GameId::SNAKE:    snakeDraw();    break;
        case GameId::TETRIS:   tetrisDraw();   break;
        case GameId::FLAPPY:   flappyDraw();   break;
        case GameId::G2048:    g2048Draw();    break;
        case GameId::BREAKOUT: breakoutDraw(); break;
        case GameId::DINO:     dinoDraw();     break;
        case GameId::SHOOTER:  shooterDraw();  break;
        case GameId::PONG:     pongDraw();     break;
        case GameId::SOKOBAN:  sokobanDraw();  break;
        case GameId::CARO:     caroDraw();     break;
        case GameId::MEMORY:   memoryDraw();   break;
        case GameId::MINES:    minesDraw();    break;
        default: break;
    }
    if (_present) _present();
}

// ============================================================================
// GAME 1: SNAKE (Rắn săn mồi — Nền cỏ xanh lá + Rắn cam trườn mượt 60 FPS)
// ============================================================================
static constexpr uint16_t SN_GRASS_A   = 0x5547; // #52A83B Fresh Green Grass
static constexpr uint16_t SN_GRASS_B   = 0x44C6; // #469830 Darker Grass Checker
static constexpr uint16_t SN_BORDER    = 0x2B24; // #2D6620 Deep Hedge Border
static constexpr uint16_t SN_HEAD_COL  = 0xFBC0; // #FF7A00 Vivid Orange Head
static constexpr uint16_t SN_BODY_A    = 0xFC63; // #FF8C1A Bright Orange Segment
static constexpr uint16_t SN_BODY_B    = 0xEB60; // #ED6C00 Deep Orange Segment
static constexpr uint16_t SN_OUTLINE   = 0xA240; // #A44800 Warm Orange Shadow
static constexpr uint16_t SN_APPLE_RED = 0xF945; // #FF2828 Crisp Red Apple

void MiniGames::snakeReset() {
    _score = 0;
    _paused = false;
    _gameOver = false;
    _snLen = 4;
    _snDx = 1; _snDy = 0;
    _snQueueCnt = 0;
    for (int i = 0; i < _snLen; ++i) {
        _snX[i] = 8 - i;
        _snY[i] = 6;
        _snPrevX[i] = _snX[i];
        _snPrevY[i] = _snY[i];
    }
    _snBonusActive = false;
    _snStepMs = 160;
    _snLastStepMs = millis();
    _snLastDrawMs = _snLastStepMs;
    memset(_snFx, 0, sizeof(_snFx));
    _snPopVal = 0;
    snakeSpawnFood();
}

void MiniGames::snakeSpawnFood() {
    for (int tries = 0; tries < 200; ++tries) {
        int8_t fx = (int8_t)random(0, SN_COLS);
        int8_t fy = (int8_t)random(0, SN_ROWS);
        bool hit = false;
        for (int i = 0; i < _snLen; ++i) {
            if (_snX[i] == fx && _snY[i] == fy) { hit = true; break; }
        }
        if (!hit && (!_snBonusActive || fx != _snBonusX || fy != _snBonusY)) {
            _snFoodX = fx; _snFoodY = fy;
            return;
        }
    }
}

void MiniGames::snakeSpawnBonus() {
    for (int tries = 0; tries < 100; ++tries) {
        int8_t bx = (int8_t)random(0, SN_COLS);
        int8_t by = (int8_t)random(0, SN_ROWS);
        bool hit = (bx == _snFoodX && by == _snFoodY);
        for (int i = 0; !hit && i < _snLen; ++i) {
            if (_snX[i] == bx && _snY[i] == by) hit = true;
        }
        if (!hit) {
            _snBonusX = bx; _snBonusY = by;
            _snBonusActive = true;
            _snBonusExpireMs = millis() + 7000;
            return;
        }
    }
}

void MiniGames::snakeInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    if (ev == BtnEvent::OK) {
        if (_gameOver) { snakeReset(); snakeDraw(1.0f); if (_present) _present(); }
        else { _paused = !_paused; snakeDraw(1.0f); if (_present) _present(); }
        return;
    }
    if (_paused || _gameOver) return;

    int8_t ndx = 0, ndy = 0;
    if (ev == BtnEvent::UP)         { ndx = 0;  ndy = -1; }
    else if (ev == BtnEvent::DOWN)  { ndx = 0;  ndy = 1;  }
    else if (ev == BtnEvent::LEFT)  { ndx = -1; ndy = 0;  }
    else if (ev == BtnEvent::RIGHT) { ndx = 1;  ndy = 0;  }
    else return;

    int8_t refDx = (_snQueueCnt > 0) ? _snQueueDx[_snQueueCnt - 1] : _snDx;
    int8_t refDy = (_snQueueCnt > 0) ? _snQueueDy[_snQueueCnt - 1] : _snDy;
    if (ndx == -refDx && ndy == -refDy) return; // Prevent 180-deg self-bite
    if (ndx == refDx && ndy == refDy) return;
    if (_snQueueCnt < 2) {
        _snQueueDx[_snQueueCnt] = ndx;
        _snQueueDy[_snQueueCnt] = ndy;
        _snQueueCnt++;
    }
}

void MiniGames::snakeTick(uint32_t now) {
    if (_paused || _gameOver) return;
    if (_snBonusActive && (int32_t)(now - _snBonusExpireMs) >= 0) {
        _snBonusActive = false;
    }

    if (now - _snLastStepMs >= _snStepMs) {
        _snLastStepMs += _snStepMs;
        if (now - _snLastStepMs > _snStepMs * 2) _snLastStepMs = now;

        // Snapshot previous positions for smooth 60 FPS gliding interpolation
        for (int i = 0; i < _snLen; ++i) {
            _snPrevX[i] = _snX[i];
            _snPrevY[i] = _snY[i];
        }

        if (_snQueueCnt > 0) {
            _snDx = _snQueueDx[0];
            _snDy = _snQueueDy[0];
            _snQueueDx[0] = _snQueueDx[1];
            _snQueueDy[0] = _snQueueDy[1];
            _snQueueCnt--;
        }

        int8_t nx = _snX[0] + _snDx;
        int8_t ny = _snY[0] + _snDy;

        if (nx < 0 || nx >= SN_COLS || ny < 0 || ny >= SN_ROWS) {
            _gameOver = true;
            saveBestScore(GameId::SNAKE, _score);
            snakeDraw(1.0f);
            if (_present) _present();
            return;
        }
        for (int i = 0; i < _snLen - 1; ++i) {
            if (_snX[i] == nx && _snY[i] == ny) {
                _gameOver = true;
                saveBestScore(GameId::SNAKE, _score);
                snakeDraw(1.0f);
                if (_present) _present();
                return;
            }
        }

        bool ateFood = (nx == _snFoodX && ny == _snFoodY);
        bool ateBonus = (_snBonusActive && nx == _snBonusX && ny == _snBonusY);

        if ((ateFood || ateBonus) && _snLen < SN_MAX) {
            _snPrevX[_snLen] = _snX[_snLen - 1];
            _snPrevY[_snLen] = _snY[_snLen - 1];
            _snLen++;
        }
        for (int i = _snLen - 1; i > 0; --i) {
            _snX[i] = _snX[i - 1];
            _snY[i] = _snY[i - 1];
        }
        _snX[0] = nx;
        _snY[0] = ny;

        if (ateFood) {
            _score += 1;
            if (_score > _best[(int)GameId::SNAKE]) _best[(int)GameId::SNAKE] = _score;
            float px = 8.0f + nx * 16.0f + 8.0f;
            float py = 34.0f + ny * 16.0f + 8.0f;
            for (int f = 0, spawned = 0; f < 10 && spawned < 8; ++f) {
                if (_snFx[f].life == 0) {
                    float a = (float)random(0, 628) * 0.01f;
                    float spd = 35.0f + (float)random(0, 65);
                    _snFx[f] = {px, py, cosf(a) * spd, sinf(a) * spd, (spawned & 1) ? G_GOLD : SN_APPLE_RED, 16};
                    spawned++;
                }
            }
            _snPopVal = 1;
            _snPopX = (int16_t)px;
            _snPopY = (int16_t)py;
            _snPopMs = now;
            snakeSpawnFood();
            if (_score % 5 == 0 && !_snBonusActive) snakeSpawnBonus();
            if (_snStepMs > 82) _snStepMs = (uint32_t)max(82, 160 - (int)_score * 2);
        }
        if (ateBonus) {
            _score += 5;
            if (_score > _best[(int)GameId::SNAKE]) _best[(int)GameId::SNAKE] = _score;
            float px = 8.0f + nx * 16.0f + 8.0f;
            float py = 34.0f + ny * 16.0f + 8.0f;
            for (int f = 0; f < 10; ++f) {
                float a = (float)f * 0.628f;
                float spd = 50.0f + (float)random(0, 70);
                _snFx[f] = {px, py, cosf(a) * spd, sinf(a) * spd, (f & 1) ? G_WHITE : G_GOLD, 20};
            }
            _snPopVal = 5;
            _snPopX = (int16_t)px;
            _snPopY = (int16_t)py;
            _snPopMs = now;
            _snBonusActive = false;
        }
    }

    // Smooth 60 FPS render (~16ms) with continuous segment interpolation & sparkles
    if (now - _snLastDrawMs >= 14) {
        float fdt = min(0.04f, (float)(now - _snLastDrawMs) / 1000.0f);
        _snLastDrawMs = now;
        stepFx(_snFx, 10, fdt, 45.0f);
        float frac = (float)(now - _snLastStepMs) / (float)_snStepMs;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        snakeDraw(frac);
        if (_present) _present();
    }
}

void MiniGames::snakeDraw(float interp) {
    const int ox = 8, oy = 34, cell = 16;
    uint32_t now = millis();
    _g->fillScreen(SN_BORDER);
    drawTopHud("Rắn săn mồi", _score, _best[(int)GameId::SNAKE]);

    // Green grass checkerboard playfield (high contrast for orange snake & red apple)
    _g->drawRoundRect(ox - 2, oy - 2, SN_COLS * cell + 4, SN_ROWS * cell + 4, 6, 0x1E62);
    for (int r = 0; r < SN_ROWS; ++r) {
        for (int c = 0; c < SN_COLS; ++c) {
            uint16_t gc = ((r + c) & 1) ? SN_GRASS_B : SN_GRASS_A;
            _g->fillRect(ox + c * cell, oy + r * cell, cell, cell, gc);
        }
    }

    // Pulsing Red Apple with soft ground shadow, leaf & glossy shine
    int fx = ox + _snFoodX * cell + cell / 2;
    int fy = oy + _snFoodY * cell + cell / 2;
    int pulse = ((now / 220) & 1) ? 1 : 0;
    _g->fillCircle(fx + 1, fy + 3, 6, 0x2342);
    _g->fillCircle(fx, fy + 1, 6 + pulse, SN_APPLE_RED);
    _g->fillCircle(fx - 2, fy - 1, 2, G_WHITE);
    _g->drawFastVLine(fx, fy - 7, 3, 0x6200);
    _g->fillCircle(fx + 2, fy - 6, 2, SN_BORDER);

    // Golden Bonus Apple (+5 pts) with pulsing aura & countdown bar
    if (_snBonusActive) {
        int bx = ox + _snBonusX * cell + cell / 2;
        int by = oy + _snBonusY * cell + cell / 2;
        _g->drawCircle(bx, by, 9 + pulse, blend565(G_GOLD, SN_GRASS_A, 140));
        _g->fillCircle(bx, by, 7, G_GOLD);
        _g->drawCircle(bx, by, 7, G_WHITE);
        _g->fillCircle(bx - 2, by - 2, 2, G_WHITE);
        uint32_t rem = (_snBonusExpireMs > now) ? (_snBonusExpireMs - now) : 0;
        int bw = (int)((rem * 16UL) / 7000UL);
        _g->fillRect(bx - 8, by + 8, bw, 2, G_GOLD);
    }

    // Smoothly interpolated Orange Snake (tail to head, connected segments + specular shine!)
    for (int i = _snLen - 1; i >= 0; --i) {
        float gx = (float)_snPrevX[i] + ((float)_snX[i] - (float)_snPrevX[i]) * interp;
        float gy = (float)_snPrevY[i] + ((float)_snY[i] - (float)_snPrevY[i]) * interp;
        int cx = ox + (int)roundf(gx * cell) + cell / 2;
        int cy = oy + (int)roundf(gy * cell) + cell / 2;

        int rad = (i == 0) ? 7 : (i >= _snLen - 2 ? 5 : 6);
        uint16_t col = (i == 0) ? SN_HEAD_COL : ((i & 1) ? SN_BODY_A : SN_BODY_B);

        // Connect smoothly to next segment toward head so body looks continuous
        if (i > 0) {
            float ngx = (float)_snPrevX[i - 1] + ((float)_snX[i - 1] - (float)_snPrevX[i - 1]) * interp;
            float ngy = (float)_snPrevY[i - 1] + ((float)_snY[i - 1] - (float)_snPrevY[i - 1]) * interp;
            int mx = ox + (int)roundf(((gx + ngx) * 0.5f) * cell) + cell / 2;
            int my = oy + (int)roundf(((gy + ngy) * 0.5f) * cell) + cell / 2;
            _g->fillCircle(mx, my, 6, col);
        }

        _g->fillCircle(cx, cy, rad + 1, SN_OUTLINE);
        _g->fillCircle(cx, cy, rad, col);
        _g->fillRect(cx - 2, cy - rad + 2, 2, 2, blend565(col, G_WHITE, 140));

        if (i == 0) {
            // Animated forked red tongue when near food or flickering every ~1.2s
            int distFood = abs(_snX[0] - _snFoodX) + abs(_snY[0] - _snFoodY);
            bool showTongue = (distFood <= 3 && ((now / 90) & 1)) || ((now % 1400) < 180);
            if (showTongue) {
                int tx0 = cx + _snDx * 7, ty0 = cy + _snDy * 7;
                int tx1 = cx + _snDx * 12, ty1 = cy + _snDy * 12;
                _g->drawLine(tx0, ty0, tx1, ty1, G_ACC);
                _g->drawPixel(tx1 + _snDx + (_snDy != 0 ? -1 : 0), ty1 + _snDy + (_snDx != 0 ? -1 : 0), G_ACC);
                _g->drawPixel(tx1 + _snDx + (_snDy != 0 ? 1 : 0), ty1 + _snDy + (_snDx != 0 ? 1 : 0), G_ACC);
            }
            // Cute eyes oriented along movement direction
            int ex1 = cx + _snDx * 3 + (_snDy != 0 ? -3 : 0);
            int ey1 = cy + _snDy * 3 + (_snDx != 0 ? -3 : 0);
            int ex2 = cx + _snDx * 3 + (_snDy != 0 ? 3 : 0);
            int ey2 = cy + _snDy * 3 + (_snDx != 0 ? 3 : 0);
            _g->fillCircle(ex1, ey1, 2, G_WHITE);
            _g->fillCircle(ex2, ey2, 2, G_WHITE);
            _g->drawPixel(ex1 + _snDx, ey1 + _snDy, G_BG);
            _g->drawPixel(ex2 + _snDx, ey2 + _snDy, G_BG);
        }
    }

    // Sparkle particles & floating +1/+5 popup
    for (int i = 0; i < 10; ++i) {
        if (_snFx[i].life > 0) {
            _g->fillCircle((int)_snFx[i].x, (int)_snFx[i].y, (_snFx[i].life > 8) ? 2 : 1, _snFx[i].col);
        }
    }
    if (_snPopVal > 0 && (now - _snPopMs) < 550) {
        int rise = (int)((now - _snPopMs) * 18 / 550);
        char pbuf[8];
        snprintf(pbuf, sizeof(pbuf), "+%u", (unsigned)_snPopVal);
        _g->setFont(_fontSm);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(_snPopVal > 1 ? G_GOLD : G_WHITE);
        _g->drawString(pbuf, _snPopX, _snPopY - 8 - rise);
    }

    if (_paused) {
        drawOverlayBox("Tạm dừng", "OK để tiếp tục", "BACK để thoát");
    } else if (_gameOver) {
        char s1[32];
        snprintf(s1, sizeof(s1), "Điểm: %lu · Cao: %lu", (unsigned long)_score, (unsigned long)_best[(int)GameId::SNAKE]);
        drawOverlayBox("Thua rồi!", s1, "OK: Chơi lại · BACK: Thoát");
    }
}

// ============================================================================
// GAME 2: TETRIS (Xếp gạch — 7 Tetrominoes + Ghost Piece + Wall Kick)
// ============================================================================
static const uint16_t TT_SHAPES[7][4] = {
    {0x0F00, 0x2222, 0x00F0, 0x4444}, // I
    {0x6600, 0x6600, 0x6600, 0x6600}, // O
    {0x4E00, 0x4640, 0x0E40, 0x4C40}, // T
    {0x6C00, 0x4620, 0x06C0, 0x8C40}, // S
    {0xC600, 0x2640, 0x0C60, 0x4C80}, // Z
    {0x8E00, 0x6440, 0x0E20, 0x44C0}, // J
    {0x2E00, 0x4460, 0x0E80, 0xC440}  // L
};

static const uint16_t TT_COLORS[8] = {
    G_BG, G_CYAN, G_GOLD, G_PURPLE, G_GREEN, G_ACC, G_BLUE, G_ORANGE
};

static inline bool ttBit(int8_t type, int8_t rot, int r, int c) {
    return (TT_SHAPES[type][rot & 3] & (0x8000 >> (r * 4 + c))) != 0;
}

void MiniGames::tetrisReset() {
    memset(_ttBoard, 0, sizeof(_ttBoard));
    memset(_ttFx, 0, sizeof(_ttFx));
    _score = 0;
    _ttLines = 0;
    _ttLevel = 1;
    _paused = false;
    _gameOver = false;
    _ttClearing = false;
    _ttClearRows = 0;
    _ttDropTrailX = -1;
    _ttHoldDir = 0;
    _ttHoldT0 = 0;
    _ttLastDasMs = 0;
    _ttLastSoftMs = 0;
    _ttDirty = true;
    _ttNext = (int8_t)random(0, 7);
    tetrisSpawn();
    _ttLastDropMs = millis();
}

void MiniGames::tetrisSpawn() {
    _ttType = _ttNext;
    _ttNext = (int8_t)random(0, 7);
    _ttRot = 0;
    _ttX = 3;
    _ttY = 0;
    if (!tetrisFits(_ttType, _ttRot, _ttX, _ttY)) {
        _gameOver = true;
        saveBestScore(GameId::TETRIS, _score);
    }
}

bool MiniGames::tetrisFits(int8_t type, int8_t rot, int8_t px, int8_t py) const {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!ttBit(type, rot, r, c)) continue;
            int bx = px + c;
            int by = py + r;
            if (bx < 0 || bx >= TT_W || by >= TT_H) return false;
            if (by >= 0 && _ttBoard[by][bx] != 0) return false;
        }
    }
    return true;
}

void MiniGames::tetrisLock() {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!ttBit(_ttType, _ttRot, r, c)) continue;
            int bx = _ttX + c;
            int by = _ttY + r;
            if (by >= 0 && by < TT_H && bx >= 0 && bx < TT_W) {
                _ttBoard[by][bx] = (uint8_t)(_ttType + 1);
            }
        }
    }
    tetrisClearLines();
}

void MiniGames::tetrisClearLines() {
    _ttClearRows = 0;
    int cleared = 0;
    for (int r = 0; r < TT_H; ++r) {
        bool full = true;
        for (int c = 0; c < TT_W; ++c) {
            if (_ttBoard[r][c] == 0) { full = false; break; }
        }
        if (full) {
            _ttClearRows |= (1UL << r);
            cleared++;
        }
    }
    if (cleared > 0) {
        _ttClearing = true;
        _ttClearT0 = millis();
        int spawned = 0;
        for (int r = 0; r < TT_H && spawned < 14; ++r) {
            if (!(_ttClearRows & (1UL << r))) continue;
            int perRow = max(2, 14 / cleared);
            for (int k = 0; k < perRow && spawned < 14; ++k) {
                float px = 110.0f + (float)random(4, 96);
                float py = 33.0f + r * 10.0f + 5.0f;
                float vx = (float)random(-75, 76);
                float vy = (float)random(-95, -15);
                _ttFx[spawned++] = {px, py, vx, vy, (k & 1) ? G_GOLD : G_CYAN, 18};
            }
        }
    } else {
        tetrisSpawn();
    }
}

void MiniGames::tetrisFinishClear() {
    int cleared = 0;
    for (int r = TT_H - 1; r >= 0; --r) {
        bool full = true;
        for (int c = 0; c < TT_W; ++c) {
            if (_ttBoard[r][c] == 0) { full = false; break; }
        }
        if (full) {
            cleared++;
            for (int y = r; y > 0; --y) {
                memcpy(_ttBoard[y], _ttBoard[y - 1], TT_W);
            }
            memset(_ttBoard[0], 0, TT_W);
            r++;
        }
    }
    if (cleared > 0) {
        static const uint16_t PTS[5] = {0, 100, 300, 500, 800};
        _score += (uint32_t)PTS[min(4, cleared)] * _ttLevel;
        _ttLines += (uint16_t)cleared;
        _ttLevel = (uint8_t)min(12, 1 + (_ttLines / 8));
        if (_score > _best[(int)GameId::TETRIS]) _best[(int)GameId::TETRIS] = _score;
    }
    _ttClearing = false;
    _ttClearRows = 0;
    _ttLastDropMs = millis();
    tetrisSpawn();
}

void MiniGames::tetrisInput(BtnEvent ev, bool isRepeat) {
    if (_gameOver) {
        if (ev == BtnEvent::OK && !isRepeat) { tetrisReset(); tetrisDraw(); if (_present) _present(); }
        return;
    }
    if (_ttClearing || isRepeat) return;
    uint32_t now = millis();
    if (ev == BtnEvent::OK) {
        // Rotate on OK (with wall kick)
        int8_t nr = (_ttRot + 1) & 3;
        static const int8_t KICKS[5] = {0, -1, 1, -2, 2};
        for (int i = 0; i < 5; ++i) {
            if (tetrisFits(_ttType, nr, _ttX + KICKS[i], _ttY)) {
                _ttRot = nr;
                _ttX += KICKS[i];
                _ttDirty = true;
                break;
            }
        }
    } else if (ev == BtnEvent::UP) {
        // Hard drop on UP with visual impact trail!
        int8_t startY = _ttY;
        while (tetrisFits(_ttType, _ttRot, _ttX, _ttY + 1)) {
            _ttY++;
            _score += 2;
        }
        if (_ttY > startY) {
            _ttDropTrailX = _ttX;
            _ttDropTrailY0 = startY;
            _ttDropTrailY1 = _ttY;
            _ttDropTrailMs = now;
        }
        if (_score > _best[(int)GameId::TETRIS]) _best[(int)GameId::TETRIS] = _score;
        tetrisLock();
        _ttLastDropMs = now;
        _ttDirty = true;
    } else if (ev == BtnEvent::LEFT) {
        if (tetrisFits(_ttType, _ttRot, _ttX - 1, _ttY)) { _ttX--; _ttDirty = true; }
        _ttHoldDir = -1; _ttHoldT0 = now; _ttLastDasMs = now;
    } else if (ev == BtnEvent::RIGHT) {
        if (tetrisFits(_ttType, _ttRot, _ttX + 1, _ttY)) { _ttX++; _ttDirty = true; }
        _ttHoldDir = 1; _ttHoldT0 = now; _ttLastDasMs = now;
    } else if (ev == BtnEvent::DOWN) {
        if (tetrisFits(_ttType, _ttRot, _ttX, _ttY + 1)) {
            _ttY++;
            _score += 1;
            _ttLastDropMs = now;
        } else {
            tetrisLock();
        }
        _ttLastSoftMs = now;
        _ttDirty = true;
    }
}

void MiniGames::tetrisTick(uint32_t now) {
    if (_paused || _gameOver) return;
    bool animActive = _ttClearing || hasActiveFx(_ttFx, 14) || (_ttDropTrailX >= 0 && (now - _ttDropTrailMs) < 130);
    if (_ttClearing && (now - _ttClearT0 >= 145UL)) {
        tetrisFinishClear();
        animActive = true;
        _ttDirty = true;
    }

    bool dropped = false;
    if (!_ttClearing) {
        // Real-time DAS (135ms) + fast ARR (45ms) horizontal glide via Buttons::heldMask()
        uint8_t held = Buttons::heldMask();
        int8_t hdir = ((held & BTN_HOLD_RIGHT) ? 1 : 0) - ((held & BTN_HOLD_LEFT) ? 1 : 0);
        if (hdir == 0) {
            _ttHoldDir = 0;
        } else if (hdir != _ttHoldDir) {
            _ttHoldDir = hdir;
            _ttHoldT0 = now;
            _ttLastDasMs = now;
        } else if ((now - _ttHoldT0 >= 135UL) && (now - _ttLastDasMs >= 45UL)) {
            _ttLastDasMs = now;
            if (tetrisFits(_ttType, _ttRot, _ttX + hdir, _ttY)) {
                _ttX += hdir;
                _ttDirty = true;
            }
        }

        // Real-time smooth continuous soft drop (45ms) while DOWN held
        if ((held & BTN_HOLD_DOWN) && (now - _ttLastSoftMs >= 45UL)) {
            _ttLastSoftMs = now;
            if (tetrisFits(_ttType, _ttRot, _ttX, _ttY + 1)) {
                _ttY++;
                _score += 1;
                _ttLastDropMs = now;
            } else {
                tetrisLock();
            }
            _ttDirty = true;
        }

        uint32_t dropMs = (uint32_t)max(95, 560 - ((int)_ttLevel - 1) * 45);
        if (now - _ttLastDropMs >= dropMs) {
            _ttLastDropMs = now;
            if (tetrisFits(_ttType, _ttRot, _ttX, _ttY + 1)) _ttY++;
            else tetrisLock();
            dropped = true;
        }
    }

    if ((animActive && (now - _lastTickMs >= 14)) || dropped || _ttDirty) {
        float dt = min(0.04f, (float)(now - _lastTickMs) / 1000.0f);
        _lastTickMs = now;
        _ttDirty = false;
        stepFx(_ttFx, 14, dt, 180.0f);
        if (_ttDropTrailX >= 0 && (now - _ttDropTrailMs) >= 130) _ttDropTrailX = -1;
        tetrisDraw();
        if (_present) _present();
    }
}

void MiniGames::tetrisDraw() {
    const int cell = 10;
    const int bx = 110, by = 33;
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("Xếp gạch", _score, _best[(int)GameId::TETRIS]);

    // Left stats card
    _g->fillRoundRect(8, 34, 92, 128, 8, G_PANEL);
    _g->drawRoundRect(8, 34, 92, 128, 8, G_LINE);
    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("Cấp độ", 54, 50);
    _g->setTextColor(G_GOLD, G_PANEL);
    _g->drawString(String(_ttLevel), 54, 70);
    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("Số hàng", 54, 102);
    _g->setTextColor(G_WHITE, G_PANEL);
    _g->drawString(String(_ttLines), 54, 122);

    // Board frame & subtle grid dots
    _g->fillRect(bx, by, TT_W * cell, TT_H * cell, 0x0842);
    _g->drawRect(bx - 1, by - 1, TT_W * cell + 2, TT_H * cell + 2, G_LINE);
    for (int r = 1; r < TT_H; ++r) {
        for (int c = 1; c < TT_W; ++c) {
            _g->drawPixel(bx + c * cell, by + r * cell, 0x18E4);
        }
    }

    // Hard drop vertical impact streak
    if (_ttDropTrailX >= 0 && (now - _ttDropTrailMs) < 120) {
        uint8_t fade = (uint8_t)(220 - ((now - _ttDropTrailMs) * 200) / 120);
        uint16_t tcol = blend565(0x0842, G_CYAN, fade);
        int ty = max(0, (int)_ttDropTrailY0);
        int th = max(1, (int)(_ttDropTrailY1 - ty));
        _g->fillRect(bx + (_ttDropTrailX + 1) * cell + 2, by + ty * cell, cell * 2 - 4, th * cell, tcol);
    }

    // Locked blocks (3D glossy bevel, or bright animated flash on clearing rows)
    for (int r = 0; r < TT_H; ++r) {
        bool rowFlash = _ttClearing && (_ttClearRows & (1UL << r));
        uint16_t flashCol = G_WHITE;
        if (rowFlash) {
            uint32_t el = now - _ttClearT0;
            flashCol = (el < 50) ? G_WHITE : ((el < 100) ? G_GOLD : G_CYAN);
        }
        for (int c = 0; c < TT_W; ++c) {
            uint8_t v = _ttBoard[r][c];
            if (v) {
                uint16_t bc = rowFlash ? flashCol : TT_COLORS[v];
                drawBevelRect(_g, bx + c * cell + 1, by + r * cell + 1, cell - 2, cell - 2, bc, 2);
            }
        }
    }

    if (!_ttClearing) {
        // Ghost landing preview
        int8_t gy = _ttY;
        while (tetrisFits(_ttType, _ttRot, _ttX, gy + 1)) gy++;
        uint16_t pcol = TT_COLORS[_ttType + 1];
        uint16_t ghostCol = blend565(0x0842, pcol, 95);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if (!ttBit(_ttType, _ttRot, r, c)) continue;
                int y = gy + r;
                if (y >= 0) _g->drawRect(bx + (_ttX + c) * cell + 1, by + y * cell + 1, cell - 2, cell - 2, ghostCol);
            }
        }

        // Active falling piece (3D glossy bevel)
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if (!ttBit(_ttType, _ttRot, r, c)) continue;
                int y = _ttY + r;
                if (y >= 0) drawBevelRect(_g, bx + (_ttX + c) * cell + 1, by + y * cell + 1, cell - 2, cell - 2, pcol, 2);
            }
        }
    }

    // Line-clear sparkle particles
    for (int i = 0; i < 14; ++i) {
        if (_ttFx[i].life > 0) {
            _g->fillCircle((int)_ttFx[i].x, (int)_ttFx[i].y, (_ttFx[i].life > 9) ? 2 : 1, _ttFx[i].col);
        }
    }

    // Right Next-Piece card
    _g->fillRoundRect(220, 34, 92, 96, 8, G_PANEL);
    _g->drawRoundRect(220, 34, 92, 96, 8, G_LINE);
    _g->setFont(_fontSm);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_SUB, G_PANEL);
    _g->drawString("Tiếp theo", 266, 48);

    uint16_t ncol = TT_COLORS[_ttNext + 1];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (ttBit(_ttNext, 0, r, c)) {
                drawBevelRect(_g, 244 + c * 11, 66 + r * 11, 9, 9, ncol, 2);
            }
        }
    }

    // Controls hint card
    _g->fillRoundRect(220, 140, 92, 92, 8, G_PANEL);
    _g->drawRoundRect(220, 140, 92, 92, 8, G_LINE);
    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("OK: Xoay", 266, 160);
    _g->drawString("Lên: Thả", 266, 184);
    _g->drawString("Xuống: Rơi", 266, 208);

    if (_gameOver) {
        char s1[32];
        snprintf(s1, sizeof(s1), "Điểm: %lu · Cao: %lu", (unsigned long)_score, (unsigned long)_best[(int)GameId::TETRIS]);
        drawOverlayBox("Hết lượt!", s1, "OK: Chơi lại · BACK: Thoát");
    }
}

// ============================================================================
// GAME 3: FLAPPY BIRD (Chim bay — 60 FPS)
// ============================================================================
void MiniGames::flappyReset() {
    _score = 0;
    _paused = false;
    _gameOver = false;
    _flStarted = false;
    _flBirdY = 122.0f;
    _flBirdVy = 0.0f;
    _flGroundX = 0.0f;
    _flCityX = 0.0f;
    _flWingTick = 0;
    memset(_flFx, 0, sizeof(_flFx));
    for (int i = 0; i < 3; ++i) {
        _flCloudX[i] = 35.0f + i * 112.0f;
        _flPipes[i].x = 240.0f + i * 118.0f;
        _flPipes[i].gapH = 72.0f;
        _flPipes[i].gapY = (float)random(68, 152);
        _flPipes[i].scored = false;
    }
    _flLastMs = millis();
}

void MiniGames::flappyInput(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    if (ev == BtnEvent::OK || ev == BtnEvent::UP) {
        if (_gameOver) {
            flappyReset();
            flappyDraw();
            if (_present) _present();
            return;
        }
        _flStarted = true;
        _flBirdVy = -175.0f;
        _flWingTick = 8;
        // Spawn tiny feather puffs on flap
        for (int i = 0, s = 0; i < 10 && s < 4; ++i) {
            if (_flFx[i].life == 0) {
                _flFx[i] = {70.0f, _flBirdY + 3.0f, -25.0f - (float)random(0, 35), (float)random(-20, 45), (s & 1) ? G_WHITE : G_GOLD, 14};
                s++;
            }
        }
    }
}

void MiniGames::flappyTick(uint32_t now) {
    if (now - _flLastMs < 14) return;
    float dt = (float)(now - _flLastMs) / 1000.0f;
    if (dt > 0.04f) dt = 0.04f;
    _flLastMs = now;

    if (_gameOver) return;

    stepFx(_flFx, 10, dt, 140.0f);
    for (int i = 0; i < 3; ++i) {
        _flCloudX[i] -= 18.0f * dt;
        if (_flCloudX[i] < -48.0f) _flCloudX[i] = TFT_WIDTH + 20.0f;
    }

    if (!_flStarted) {
        _flBirdY = 122.0f + sinf((float)now * 0.006f) * 6.0f;
        _flGroundX = fmodf(_flGroundX + 55.0f * dt, 24.0f);
        _flCityX = fmodf(_flCityX + 20.0f * dt, 160.0f);
        flappyDraw();
        if (_present) _present();
        return;
    }

    _flBirdVy += 470.0f * dt;
    if (_flBirdVy > 260.0f) _flBirdVy = 260.0f;
    _flBirdY += _flBirdVy * dt;
    if (_flWingTick > 0) _flWingTick--;

    float speed = 92.0f + min(55.0f, (float)_score * 1.8f);
    _flGroundX = fmodf(_flGroundX + speed * dt, 24.0f);
    _flCityX = fmodf(_flCityX + speed * 0.34f * dt, 160.0f);

    const float birdX = 76.0f;
    const float birdR = 8.0f;
    const float groundY = 222.0f;

    if (_flBirdY - birdR < 27.0f) { _flBirdY = 27.0f + birdR; _flBirdVy = 0; }
    if (_flBirdY + birdR >= groundY) {
        _flBirdY = groundY - birdR;
        _gameOver = true;
        saveBestScore(GameId::FLAPPY, _score);
    }

    for (int i = 0; i < 3; ++i) {
        _flPipes[i].x -= speed * dt;
        if (_flPipes[i].x < -36.0f) {
            float maxX = _flPipes[0].x;
            for (int j = 1; j < 3; ++j) if (_flPipes[j].x > maxX) maxX = _flPipes[j].x;
            _flPipes[i].x = maxX + 118.0f;
            _flPipes[i].gapH = max(58.0f, 72.0f - (float)_score * 0.45f);
            _flPipes[i].gapY = (float)random(66, 154);
            _flPipes[i].scored = false;
        }
        if (!_flPipes[i].scored && _flPipes[i].x + 16.0f < birdX) {
            _flPipes[i].scored = true;
            _score++;
            if (_score > _best[(int)GameId::FLAPPY]) _best[(int)GameId::FLAPPY] = _score;
            for (int f = 0, s = 0; f < 10 && s < 4; ++f) {
                if (_flFx[f].life == 0) {
                    _flFx[f] = {birdX + 8.0f, _flBirdY - 12.0f, (float)random(-40, 41), -45.0f - (float)random(0, 35), G_GOLD, 18};
                    s++;
                }
            }
        }
        // Forgiving pipe collision check
        if (birdX + birdR - 2.0f > _flPipes[i].x && birdX - birdR + 2.0f < _flPipes[i].x + 32.0f) {
            float topEnd = _flPipes[i].gapY - _flPipes[i].gapH * 0.5f;
            float botStart = _flPipes[i].gapY + _flPipes[i].gapH * 0.5f;
            if (_flBirdY - birdR + 2.0f < topEnd || _flBirdY + birdR - 2.0f > botStart) {
                _gameOver = true;
                saveBestScore(GameId::FLAPPY, _score);
            }
        }
    }

    flappyDraw();
    if (_present) _present();
}

void MiniGames::flappyDraw() {
    // 6-band Twilight Sky Gradient
    static const uint16_t SKY_BANDS[6] = {0x0886, 0x10E9, 0x194B, 0x218D, 0x31AC, 0x41CD};
    const int groundY = 222;
    for (int b = 0; b < 6; ++b) {
        _g->fillRect(0, 27 + b * 33, TFT_WIDTH, 34, SKY_BANDS[b]);
    }
    drawTopHud("Chim bay", _score, _best[(int)GameId::FLAPPY]);

    // Subtle stars near upper twilight sky
    static const uint16_t STARS[8][2] = {{30,42},{95,38},{165,52},{240,40},{290,62},{55,75},{205,68},{275,85}};
    uint32_t twk = millis() / 420;
    for (int i = 0; i < 8; ++i) {
        _g->drawPixel(STARS[i][0], STARS[i][1], ((twk + i) & 3) ? G_SUB : G_WHITE);
    }

    // Parallax drifting clouds
    for (int i = 0; i < 3; ++i) {
        int cx = (int)_flCloudX[i];
        int cy = 62 + (i & 1) * 26;
        uint16_t clCol = 0x320F;
        _g->fillRoundRect(cx, cy, 34, 10, 5, clCol);
        _g->fillCircle(cx + 10, cy, 6, clCol);
        _g->fillCircle(cx + 21, cy - 2, 7, clCol);
    }

    // Parallax distant city skyline silhouette
    static const uint8_t BLD_H[5] = {34, 52, 26, 44, 38};
    int cxOff = -(int)_flCityX;
    for (int x = cxOff, idx = 0; x < TFT_WIDTH; x += 32, idx++) {
        int h = BLD_H[idx % 5];
        int by = groundY - h;
        _g->fillRect(x, by, 28, h, 0x18E6);
        _g->drawFastHLine(x, by, 28, 0x2969);
        for (int wy = by + 6; wy < groundY - 8; wy += 10) {
            if (((idx + wy) & 1) == 0) _g->fillRect(x + 6, wy, 3, 4, 0xAD28);
            if (((idx * 3 + wy) & 3) == 0) _g->fillRect(x + 17, wy, 3, 4, 0xFD45);
        }
    }

    // 3D Shaded Glossy Pipes
    uint16_t pipeDark = blend565(G_GREEN2, 0x0000, 90);
    uint16_t pipeShine = blend565(G_GREEN, G_WHITE, 120);
    for (int i = 0; i < 3; ++i) {
        int px = (int)roundf(_flPipes[i].x);
        if (px > TFT_WIDTH || px + 34 < 0) continue;
        int topH = (int)roundf(_flPipes[i].gapY - _flPipes[i].gapH * 0.5f) - 27;
        int botY = (int)roundf(_flPipes[i].gapY + _flPipes[i].gapH * 0.5f);
        if (topH > 0) {
            _g->fillRect(px, 27, 32, topH, G_GREEN2);
            _g->fillRect(px + 2, 27, 7, topH, G_GREEN);
            _g->fillRect(px + 5, 27, 2, topH, pipeShine);
            _g->fillRect(px + 25, 27, 7, topH, pipeDark);
            drawBevelRect(_g, px - 2, 27 + topH - 11, 36, 11, G_GREEN, 3);
        }
        if (botY < groundY) {
            int bh = groundY - botY;
            _g->fillRect(px, botY, 32, bh, G_GREEN2);
            _g->fillRect(px + 2, botY, 7, bh, G_GREEN);
            _g->fillRect(px + 5, botY, 2, bh, pipeShine);
            _g->fillRect(px + 25, botY, 7, bh, pipeDark);
            drawBevelRect(_g, px - 2, botY, 36, 11, G_GREEN, 3);
        }
    }

    // 3D Scrolling Ground
    _g->fillRect(0, groundY, TFT_WIDTH, 4, G_GREEN);
    _g->drawFastHLine(0, groundY, TFT_WIDTH, pipeShine);
    _g->fillRect(0, groundY + 4, TFT_WIDTH, TFT_HEIGHT - (groundY + 4), G_PANEL);
    int gx = -(int)_flGroundX;
    for (int x = gx; x < TFT_WIDTH; x += 24) {
        _g->drawLine(x, groundY + 5, x + 10, TFT_HEIGHT - 1, G_LINE);
    }

    // Feather & score sparkle particles
    for (int i = 0; i < 10; ++i) {
        if (_flFx[i].life > 0) {
            _g->fillCircle((int)_flFx[i].x, (int)_flFx[i].y, 2, _flFx[i].col);
        }
    }

    // Expressive Bird with velocity pitch & shaded wing
    int bx = 76;
    int by = (int)roundf(_flBirdY);
    int pitch = constrain((int)(_flBirdVy / 65.0f), -3, 4);
    _g->fillCircle(bx, by, 10, blend565(G_ORANGE, 0x0000, 90));
    _g->fillCircle(bx, by, 9, G_GOLD);
    _g->fillCircle(bx - 1, by - 3, 5, blend565(G_GOLD, G_WHITE, 85));
    _g->fillCircle(bx + 4, by - 3 + pitch / 2, 3, G_WHITE);
    _g->drawPixel(bx + 5, by - 3 + pitch / 2, G_BG);
    _g->fillTriangle(bx + 8, by - 2 + pitch, bx + 8, by + 3 + pitch, bx + 15, by + 1 + pitch, G_ACC);
    int wy = (_flWingTick > 3) ? (by - 4) : (by + 1);
    drawBevelRect(_g, bx - 9, wy, 10, 5, G_ORANGE, 2);

    if (!_flStarted && !_gameOver) {
        _g->fillRoundRect(68, 170, 184, 24, 12, G_PANEL);
        _g->drawRoundRect(68, 170, 184, 24, 12, G_CYAN);
        _g->setFont(_fontSm);
        _g->setTextDatum(MC_DATUM);
        _g->setTextColor(G_WHITE, G_PANEL);
        _g->drawString("Bấm Lên hoặc OK để bay", TFT_WIDTH / 2, 182);
    } else if (_gameOver) {
        char s1[32];
        snprintf(s1, sizeof(s1), "Điểm: %lu · Cao: %lu", (unsigned long)_score, (unsigned long)_best[(int)GameId::FLAPPY]);
        drawOverlayBox("Va chạm!", s1, "OK: Chơi lại · BACK: Thoát");
    }
}

// ============================================================================
// GAME 4: 2048 (Classic Warm High-Contrast Palette + Smooth Tile Slide + Undo)
// ============================================================================
static constexpr uint16_t G2_BOARD_BG = 0xBD74; // #BBADA0 Classic 2048 Frame
static constexpr uint16_t G2_EMPTY_BG = 0xCE16; // #CDC1B4 Empty Cell
static constexpr uint16_t G2_DARK_TXT = 0x4A07; // #4A423A Crisp Dark Ink (for 2 & 4)

void MiniGames::g2048Reset() {
    memset(_g2Board, 0, sizeof(_g2Board));
    memset(_g2UndoBoard, 0, sizeof(_g2UndoBoard));
    memset(_g2Merged, 0, sizeof(_g2Merged));
    _score = 0;
    _g2UndoScore = 0;
    _g2CanUndo = false;
    _paused = false;
    _gameOver = false;
    _g2Won = false;
    _g2Sliding = false;
    _g2SlideCnt = 0;
    _g2LastGain = 0;
    _g2NewR = -1; _g2NewC = -1;
    g2048Spawn();
    g2048Spawn();
    _g2PopT0 = millis();
}

bool MiniGames::g2048Spawn() {
    int emptyR[16], emptyC[16], cnt = 0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (_g2Board[r][c] == 0) { emptyR[cnt] = r; emptyC[cnt] = c; cnt++; }
    if (cnt == 0) return false;
    int pick = random(0, cnt);
    _g2NewR = (int8_t)emptyR[pick];
    _g2NewC = (int8_t)emptyC[pick];
    _g2Board[_g2NewR][_g2NewC] = (random(0, 10) == 0) ? 4 : 2;
    _g2PopT0 = millis();
    return true;
}

bool MiniGames::g2048CanMove() const {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (_g2Board[r][c] == 0) return true;
            if (c < 3 && _g2Board[r][c] == _g2Board[r][c + 1]) return true;
            if (r < 3 && _g2Board[r][c] == _g2Board[r + 1][c]) return true;
        }
    }
    return false;
}

bool MiniGames::g2048Move(int dir) {
    uint16_t prevBoard[4][4];
    memcpy(prevBoard, _g2Board, sizeof(prevBoard));
    uint32_t prevScore = _score;

    memset(_g2Merged, 0, sizeof(_g2Merged));
    _g2SlideCnt = 0;
    bool moved = false;
    uint32_t gain = 0;

    for (int i = 0; i < 4; ++i) {
        struct CellRef { uint16_t val; int8_t r; int8_t c; };
        CellRef src[4];
        int sc = 0;
        for (int j = 0; j < 4; ++j) {
            int r = (dir == 0) ? j : (dir == 1) ? (3 - j) : i;
            int c = (dir == 2) ? j : (dir == 3) ? (3 - j) : i;
            if (_g2Board[r][c] != 0) {
                src[sc++] = {_g2Board[r][c], (int8_t)r, (int8_t)c};
            }
        }

        uint16_t fin[4] = {0, 0, 0, 0};
        bool mrg[4] = {false, false, false, false};
        int outIdx = 0;
        for (int k = 0; k < sc; ++k) {
            int tr = (dir == 0) ? outIdx : (dir == 1) ? (3 - outIdx) : i;
            int tc = (dir == 2) ? outIdx : (dir == 3) ? (3 - outIdx) : i;
            if (k + 1 < sc && src[k].val == src[k + 1].val) {
                uint16_t nv = src[k].val * 2;
                fin[outIdx] = nv;
                mrg[outIdx] = true;
                gain += nv;
                if (nv == 2048) _g2Won = true;
                if (_g2SlideCnt < 16) _g2Slides[_g2SlideCnt++] = {src[k].val, src[k].r, src[k].c, (int8_t)tr, (int8_t)tc};
                if (_g2SlideCnt < 16) _g2Slides[_g2SlideCnt++] = {src[k + 1].val, src[k + 1].r, src[k + 1].c, (int8_t)tr, (int8_t)tc};
                k++;
                outIdx++;
            } else {
                fin[outIdx] = src[k].val;
                if (_g2SlideCnt < 16) _g2Slides[_g2SlideCnt++] = {src[k].val, src[k].r, src[k].c, (int8_t)tr, (int8_t)tc};
                outIdx++;
            }
        }

        for (int j = 0; j < 4; ++j) {
            int r = (dir == 0) ? j : (dir == 1) ? (3 - j) : i;
            int c = (dir == 2) ? j : (dir == 3) ? (3 - j) : i;
            if (_g2Board[r][c] != fin[j]) moved = true;
            _g2Board[r][c] = fin[j];
            _g2Merged[r][c] = mrg[j];
        }
    }

    if (moved) {
        memcpy(_g2UndoBoard, prevBoard, sizeof(prevBoard));
        _g2UndoScore = prevScore;
        _g2CanUndo = true;
        _score += gain;
        if (_score > _best[(int)GameId::G2048]) _best[(int)GameId::G2048] = _score;
        if (gain > 0) {
            _g2LastGain = (uint16_t)min(65535UL, (unsigned long)gain);
            _g2GainT0 = millis();
        }
        _g2SlideT0 = millis();
        _g2Sliding = true;
    }
    return moved;
}

void MiniGames::g2048Input(BtnEvent ev, bool isRepeat) {
    if (isRepeat) return;
    if (ev == BtnEvent::OK) {
        if (_gameOver) {
            g2048Reset();
            g2048Draw();
            if (_present) _present();
        } else if (_g2CanUndo) {
            // 1-step Undo!
            memcpy(_g2Board, _g2UndoBoard, sizeof(_g2Board));
            _score = _g2UndoScore;
            _g2CanUndo = false;
            _g2Sliding = false;
            memset(_g2Merged, 0, sizeof(_g2Merged));
            _g2NewR = -1; _g2NewC = -1;
            g2048Draw();
            if (_present) _present();
        }
        return;
    }
    if (_gameOver) return;

    int dir = -1;
    if (ev == BtnEvent::UP)         dir = 0;
    else if (ev == BtnEvent::DOWN)  dir = 1;
    else if (ev == BtnEvent::LEFT)  dir = 2;
    else if (ev == BtnEvent::RIGHT) dir = 3;
    if (dir < 0) return;

    if (g2048Move(dir)) {
        g2048Spawn();
        if (!g2048CanMove()) {
            _gameOver = true;
            saveBestScore(GameId::G2048, _score);
        }
        _lastTickMs = millis();
        g2048Draw();
        if (_present) _present();
    }
}

void MiniGames::g2048Tick(uint32_t now) {
    bool needDraw = false;
    if (_g2Sliding) {
        if (now - _g2SlideT0 >= 105) {
            _g2Sliding = false;
            _g2PopT0 = now;
        }
        needDraw = true;
    } else if (now - _g2PopT0 <= 130) {
        needDraw = true;
    } else if (_g2LastGain > 0 && now - _g2GainT0 <= 650) {
        needDraw = true;
    } else if (_g2LastGain > 0) {
        _g2LastGain = 0;
        needDraw = true;
    }

    if (needDraw && now - _lastTickMs >= 16) {
        _lastTickMs = now;
        g2048Draw();
        if (_present) _present();
    }
}

static uint16_t g2048TileColor(uint16_t v) {
    switch (v) {
        case 0:    return G2_EMPTY_BG;
        case 2:    return 0xEF3B; // #EEE4DA Warm Cream
        case 4:    return 0xEEFA; // #EDE0C8 Sand
        case 8:    return 0xF58F; // #F2B179 Peach Orange
        case 16:   return 0xF4AC; // #F59563 Coral Orange
        case 32:   return 0xF3EB; // #F67C5F Salmon Red
        case 64:   return 0xF2E7; // #F65E3B Vivid Red-Orange
        case 128:  return 0xEE6E; // #EDCF72 Warm Gold
        case 256:  return 0xEE4C; // #EDCC61 Bright Gold
        case 512:  return 0xEE4A; // #EDC850 Deep Gold
        case 1024: return 0xEE27; // #EDC53F Rich Amber
        case 2048: return 0xFE20; // #FFC400 Pure Gold
        default:   return G_ACC;  // #FF453A Super Tile
    }
}

static void drawG2Tile(lgfx::LGFXBase* g, const lgfx::IFont* fSm, const lgfx::IFont* fLg,
                       int x, int y, int sz, uint16_t v) {
    uint16_t col = g2048TileColor(v);
    if (v >= 128 && ((millis() / 250) & 1)) {
        g->drawRoundRect(x - 1, y - 1, sz + 2, sz + 2, 7, G_GOLD);
    }
    g->fillRoundRect(x, y, sz, sz, 6, col);
    if (sz >= 22) {
        g->fillRect(x + 3, y + sz - 2, sz - 6, 2, MiniGames::blend565(col, 0x0000, 105));
        g->drawFastHLine(x + 3, y, sz - 6, MiniGames::blend565(col, 0xFFFF, 95));
    }
    if (v >= 2048) g->drawRoundRect(x, y, sz, sz, 6, G_WHITE);
    if (v > 0 && sz >= 28) {
        char nb[8];
        snprintf(nb, sizeof(nb), "%u", v);
        g->setFont((v >= 100) ? fSm : fLg);
        g->setTextDatum(MC_DATUM);
        g->setTextColor((v <= 4) ? G2_DARK_TXT : G_WHITE, col);
        g->drawString(nb, x + sz / 2, y + sz / 2 - 1);
    }
}

void MiniGames::g2048Draw() {
    uint32_t now = millis();
    _g->fillScreen(G_BG);
    drawTopHud("2048", _score, _best[(int)GameId::G2048]);

    const int bx = 12, by = 34, tile = 44, gap = 5;
    _g->fillRoundRect(bx - 5, by - 5, 4 * tile + 3 * gap + 10, 4 * tile + 3 * gap + 10, 9, G2_BOARD_BG);

    // Always draw empty cell slots underneath
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            _g->fillRoundRect(bx + c * (tile + gap), by + r * (tile + gap), tile, tile, 6, G2_EMPTY_BG);
        }
    }

    if (_g2Sliding) {
        // Phase 1: Smooth ease-out slide of tiles from old positions to destination
        float t = (float)(now - _g2SlideT0) / 105.0f;
        if (t > 1.0f) t = 1.0f;
        float u = 1.0f - t;
        float e = 1.0f - u * u * u;
        for (int i = 0; i < _g2SlideCnt; ++i) {
            const G2Slide& s = _g2Slides[i];
            float fr = (float)s.fromR + ((float)s.toR - (float)s.fromR) * e;
            float fc = (float)s.fromC + ((float)s.toC - (float)s.fromC) * e;
            int x = bx + (int)roundf(fc * (tile + gap));
            int y = by + (int)roundf(fr * (tile + gap));
            drawG2Tile(_g, _fontSm, _fontLg, x, y, tile, s.val);
        }
    } else {
        // Phase 2: Settled board with crisp pop on merged & newly spawned tiles
        float pop = (float)(now - _g2PopT0) / 120.0f;
        if (pop > 1.0f) pop = 1.0f;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                uint16_t v = _g2Board[r][c];
                if (v == 0) continue;
                int x = bx + c * (tile + gap);
                int y = by + r * (tile + gap);
                int pad = 0;
                if (r == _g2NewR && c == _g2NewC && pop < 1.0f) {
                    pad = (int)((1.0f - pop) * 10.0f);
                } else if (_g2Merged[r][c] && pop < 1.0f) {
                    pad = (pop < 0.5f) ? -2 : -1; // subtle outward pop
                }
                drawG2Tile(_g, _fontSm, _fontLg, x + pad, y + pad, tile - pad * 2, v);
            }
        }
    }

    // Right info panel
    _g->fillRoundRect(218, 34, 94, 196, 10, G_PANEL);
    _g->drawRoundRect(218, 34, 94, 196, 10, G_LINE);
    _g->setFont(_fontLg);
    _g->setTextDatum(MC_DATUM);
    _g->setTextColor(G_GOLD, G_PANEL);
    _g->drawString("2048", 265, 56);

    _g->setFont(_fontSm);
    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("Điểm", 265, 84);
    _g->setTextColor(G_WHITE, G_PANEL);
    _g->drawString(String(_score), 265, 102);

    if (_g2LastGain > 0 && (now - _g2GainT0) < 650) {
        int rise = (int)((now - _g2GainT0) * 12 / 650);
        char gbuf[12];
        snprintf(gbuf, sizeof(gbuf), "+%u", _g2LastGain);
        _g->setTextColor(G_GREEN, G_PANEL);
        _g->drawString(gbuf, 265, 126 - rise);
    }

    _g->setTextColor(G_DIM, G_PANEL);
    _g->drawString("Kỷ lục", 265, 144);
    _g->setTextColor(G_GOLD, G_PANEL);
    _g->drawString(String(_best[(int)GameId::G2048]), 265, 162);

    // Undo / Status pill at bottom of panel
    if (_g2Won) {
        _g->setTextColor(G_GREEN, G_PANEL);
        _g->drawString("Đạt 2048!", 265, 190);
    }
    if (_g2CanUndo) {
        drawBevelRect(_g, 226, 200, 78, 22, G_SEL, 8);
        _g->setTextColor(G_WHITE, G_SEL);
        _g->drawString("OK: Lùi", 265, 211);
    } else {
        _g->setTextColor(G_DIM, G_PANEL);
        _g->drawString("4 hướng", 265, 211);
    }

    if (_gameOver) {
        char s1[32];
        snprintf(s1, sizeof(s1), "Điểm: %lu · Cao: %lu", (unsigned long)_score, (unsigned long)_best[(int)GameId::G2048]);
        drawOverlayBox("Hết nước đi!", s1, "OK: Chơi lại · BACK: Thoát");
    }
}
