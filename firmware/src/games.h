#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include "buttons.h"

enum class GameId : uint8_t {
    SNAKE = 0,
    TETRIS,
    FLAPPY,
    G2048,
    COUNT
};

class MiniGames {
public:
    void begin(lgfx::LGFXBase* canvas, const lgfx::IFont* fontSm, const lgfx::IFont* fontLg,
               void (*presentCb)());

    void start(GameId id);
    void stop();
    bool isRunning() const { return _running; }
    GameId currentGame() const { return _game; }
    bool needsHighFps() const;

    // Returns false if user pressed BACK to exit the game
    bool handleButton(BtnEvent ev, bool isRepeat);
    void tick();

    uint32_t getBestScore(GameId id) const;
    static const char* getGameTitle(GameId id);
    static const char* getGameSubtitle(GameId id);

private:
    lgfx::LGFXBase*    _g = nullptr;
    const lgfx::IFont* _fontSm = nullptr;
    const lgfx::IFont* _fontLg = nullptr;
    void (*_present)() = nullptr;

    bool     _running = false;
    bool     _paused = false;
    bool     _gameOver = false;
    GameId   _game = GameId::SNAKE;
    uint32_t _score = 0;
    uint32_t _best[4]{};
    uint32_t _lastTickMs = 0;
    bool     _dirty = true;

    void loadBestScores();
    void saveBestScore(GameId id, uint32_t score);
    void drawTopHud(const char* title, uint32_t score, uint32_t best);
    void drawOverlayBox(const char* heading, const char* line1, const char* line2);

    // --- 1. SNAKE (60 FPS smooth interpolation) ---
    static constexpr int SN_COLS = 19;
    static constexpr int SN_ROWS = 12;
    static constexpr int SN_MAX  = SN_COLS * SN_ROWS;
    int8_t   _snX[SN_MAX]{};
    int8_t   _snY[SN_MAX]{};
    int8_t   _snPrevX[SN_MAX]{};
    int8_t   _snPrevY[SN_MAX]{};
    int      _snLen = 0;
    int8_t   _snDx = 1, _snDy = 0;
    int8_t   _snQueueDx[2]{}, _snQueueDy[2]{};
    int      _snQueueCnt = 0;
    int8_t   _snFoodX = 10, _snFoodY = 6;
    bool     _snBonusActive = false;
    int8_t   _snBonusX = 0, _snBonusY = 0;
    uint32_t _snBonusExpireMs = 0;
    uint32_t _snStepMs = 155;
    uint32_t _snLastStepMs = 0;
    uint32_t _snLastDrawMs = 0;

    void snakeReset();
    void snakeSpawnFood();
    void snakeSpawnBonus();
    void snakeInput(BtnEvent ev, bool isRepeat);
    void snakeTick(uint32_t now);
    void snakeDraw(float interp = 1.0f);

    // --- 2. TETRIS ---
    static constexpr int TT_W = 10;
    static constexpr int TT_H = 20;
    uint8_t  _ttBoard[TT_H][TT_W]{};
    int8_t   _ttType = 0, _ttNext = 0, _ttRot = 0;
    int8_t   _ttX = 3, _ttY = 0;
    uint16_t _ttLines = 0;
    uint8_t  _ttLevel = 1;
    uint32_t _ttLastDropMs = 0;

    void tetrisReset();
    void tetrisSpawn();
    bool tetrisFits(int8_t type, int8_t rot, int8_t px, int8_t py) const;
    void tetrisLock();
    void tetrisClearLines();
    void tetrisInput(BtnEvent ev, bool isRepeat);
    void tetrisTick(uint32_t now);
    void tetrisDraw();

    // --- 3. FLAPPY BIRD ---
    struct Pipe { float x; float gapY; float gapH; bool scored; };
    float    _flBirdY = 120.0f;
    float    _flBirdVy = 0.0f;
    bool     _flStarted = false;
    float    _flGroundX = 0.0f;
    uint8_t  _flWingTick = 0;
    Pipe     _flPipes[3]{};
    uint32_t _flLastMs = 0;

    void flappyReset();
    void flappyInput(BtnEvent ev, bool isRepeat);
    void flappyTick(uint32_t now);
    void flappyDraw();

    // --- 4. 2048 (Smooth Slide Animation + Merge Pop + 1-Step Undo) ---
    struct G2Slide {
        uint16_t val;
        int8_t   fromR, fromC;
        int8_t   toR, toC;
    };
    uint16_t _g2Board[4][4]{};
    uint16_t _g2UndoBoard[4][4]{};
    uint32_t _g2UndoScore = 0;
    bool     _g2CanUndo = false;
    bool     _g2Won = false;
    bool     _g2Merged[4][4]{};
    G2Slide  _g2Slides[16]{};
    int      _g2SlideCnt = 0;
    int8_t   _g2NewR = -1, _g2NewC = -1;
    uint32_t _g2SlideT0 = 0;
    uint32_t _g2PopT0 = 0;
    bool     _g2Sliding = false;
    uint16_t _g2LastGain = 0;
    uint32_t _g2GainT0 = 0;

    void g2048Reset();
    bool g2048Spawn();
    bool g2048Move(int dir); // 0=UP, 1=DOWN, 2=LEFT, 3=RIGHT
    bool g2048CanMove() const;
    void g2048Input(BtnEvent ev, bool isRepeat);
    void g2048Tick(uint32_t now);
    void g2048Draw();
};
