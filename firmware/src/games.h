#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include "buttons.h"

enum class GameId : uint8_t {
    SNAKE = 0,
    TETRIS,
    FLAPPY,
    G2048,
    BREAKOUT,
    DINO,
    SHOOTER,
    PONG,
    SOKOBAN,
    CARO,
    MEMORY,
    MINES,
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
    void redraw();

    uint32_t getBestScore(GameId id) const;
    static const char* getGameTitle(GameId id);
    static const char* getGameSubtitle(GameId id);

    static uint16_t blend565(uint16_t a, uint16_t b, uint8_t t);
    static void drawBevelRect(lgfx::LGFXBase* g, int x, int y, int w, int h, uint16_t base, uint8_t r = 2);

    // --- Shared POD State Types for Games 5..12 ---
    struct FxDot {
        float    x, y, vx, vy;
        uint16_t col;
        uint8_t  life;
    };

    static void stepFx(FxDot* arr, int count, float dt, float grav = 0.0f);
    static bool hasActiveFx(const FxDot* arr, int count);

    struct BreakoutState {
        static constexpr int ROWS = 5;
        static constexpr int COLS = 10;
        uint8_t  bricks[ROWS][COLS];
        float    padX, padVx, padW;
        float    ballX, ballY, vx, vy;
        float    trailX[6], trailY[6];
        uint8_t  trailHead;
        uint8_t  lives, level, combo;
        bool     launched;
        bool     puActive;
        float    puX, puY;
        uint8_t  puType; // 1=Wide, 2=+Life
        uint32_t wideUntilMs;
        uint32_t padFlashMs;
        FxDot    fx[16];
        uint32_t lastMs;
    };

    struct DinoState {
        struct Obs {
            float   x;
            uint8_t type; // 0=small cactus, 1=tall cactus, 2=cluster, 3=bird
            int8_t  yOff;
            uint8_t w, h;
            bool    active;
        };
        float    dinoY, vy, speed, dist, groundX, mtX, nightMix;
        float    cloudX[3];
        int8_t   cloudY[3];
        bool     ducking;
        uint8_t  legFrame;
        uint32_t lastLegMs;
        uint32_t spawnInMs;
        Obs      obs[4];
        FxDot    fx[10];
        uint32_t lastMs;
    };

    struct ShooterState {
        struct Bullet   { float x, y, vx, vy; bool active, fromEnemy; };
        struct Enemy    { float x, y, phase; uint8_t type, hp; bool active; };
        struct Star     { int16_t x; float y; uint8_t spd; };
        float    shipX, shipVx;
        uint8_t  lives, wave;
        uint32_t dblUntilMs, shieldUntilMs, lastFireMs, bannerUntilMs, hitFlashMs;
        bool     puActive;
        float    puX, puY;
        uint8_t  puType; // 1=DoubleShot, 2=Shield, 3=+Life
        Bullet   bul[22];
        Enemy    ene[12];
        uint8_t  eneFlash[12];
        Star     stars[20];
        FxDot    part[18];
        uint32_t lastMs;
    };

    struct PongState {
        float    p1Y, p1Vy, aiY, bx, by, vx, vy;
        float    trailX[8], trailY[8];
        uint8_t  trailHead;
        uint8_t  p1Pts, aiPts, difficulty;
        bool     serving, playerWon;
        uint32_t serveUntilMs, p1FlashMs, aiFlashMs, lastMs;
        FxDot    fx[12];
    };

    struct SokobanState {
        struct UndoStep { int8_t dx, dy; bool pushed; };
        uint8_t  level;
        uint16_t moves;
        bool     levelWon;
        int8_t   px, py;
        int8_t   fromPx, fromPy, boxFromX, boxFromY, boxToX, boxToY;
        int8_t   faceDx, faceDy;
        bool     anim, animBox;
        uint32_t animT0, lastHoldStepMs;
        uint8_t  grid[9][12]; // 0=floor,1=wall,2=goal,3=box,4=box_on_goal
        UndoStep undo[40];
        uint8_t  undoHead, undoCnt;
    };

    struct CaroState {
        uint8_t  board[9][9]; // 0=empty, 1=player X, 2=AI O
        int8_t   curR, curC, lastR, lastC;
        float    visR, visC;
        int8_t   winR[5], winC[5];
        uint8_t  winState; // 0=playing, 1=player won, 2=ai won, 3=draw
        bool     aiPending;
        uint32_t aiAtMs, lastPlaceMs, lastCurMs;
    };

    struct MemoryState {
        uint8_t  cards[16]; // 0..7 pairs
        uint8_t  state[16]; // 0=hidden, 1=flipped, 2=matched
        int8_t   cur, firstIdx, secondIdx;
        float    visR, visC;
        uint8_t  matchedPairs, stage;
        uint16_t moves;
        bool     waitingFlip, stageWon;
        uint32_t flipUntilMs, lastCurMs;
        uint32_t flipT0[16];
        bool     flipToFace[16];
        FxDot    fx[12];
    };

    struct MinesState {
        uint8_t  grid[8][12]; // bits 0-3: adj, bit4: revealed, bit5: flagged, bit7: mine
        int8_t   curR, curC;
        float    visR, visC;
        bool     inModeBar, flagMode, generated, won;
        uint8_t  minesTotal, flagsUsed, level;
        uint16_t revealedCnt;
        bool     okPending;
        uint32_t okPendingMs;
        int8_t   okPendingR, okPendingC;
        uint32_t revT0, lastCurMs;
        int8_t   revOriginR, revOriginC;
    };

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
    uint32_t _best[(int)GameId::COUNT]{};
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
    FxDot    _snFx[10]{};
    uint8_t  _snPopVal = 0;
    int16_t  _snPopX = 0, _snPopY = 0;
    uint32_t _snPopMs = 0;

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
    bool     _ttClearing = false;
    uint32_t _ttClearRows = 0;
    uint32_t _ttClearT0 = 0;
    FxDot    _ttFx[14]{};
    int8_t   _ttDropTrailX = -1, _ttDropTrailY0 = 0, _ttDropTrailY1 = 0;
    uint32_t _ttDropTrailMs = 0;
    int8_t   _ttHoldDir = 0;
    uint32_t _ttHoldT0 = 0, _ttLastDasMs = 0, _ttLastSoftMs = 0;
    bool     _ttDirty = true;

    void tetrisReset();
    void tetrisSpawn();
    bool tetrisFits(int8_t type, int8_t rot, int8_t px, int8_t py) const;
    void tetrisLock();
    void tetrisClearLines();
    void tetrisFinishClear();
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
    FxDot    _flFx[10]{};
    float    _flCloudX[3]{};
    float    _flCityX = 0.0f;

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

    union ExtraState {
        BreakoutState bk;
        DinoState     dn;
        ShooterState  sp;
        PongState     pg;
        SokobanState  sk;
        CaroState     cr;
        MemoryState   mm;
        MinesState    ms;
    } _ex{};

    // --- 5..12 Methods (implemented in games_extra.cpp) ---
    void breakoutReset(); void breakoutInput(BtnEvent ev, bool isRepeat); void breakoutTick(uint32_t now); void breakoutDraw();
    void dinoReset();     void dinoInput(BtnEvent ev, bool isRepeat);     void dinoTick(uint32_t now);     void dinoDraw();
    void shooterReset();  void shooterInput(BtnEvent ev, bool isRepeat);  void shooterTick(uint32_t now);  void shooterDraw();
    void pongReset();     void pongInput(BtnEvent ev, bool isRepeat);     void pongTick(uint32_t now);     void pongDraw();
    void sokobanReset();  void sokobanLoad(uint8_t lvl); void sokobanInput(BtnEvent ev, bool isRepeat); void sokobanTick(uint32_t now); void sokobanDraw();
    void caroReset();     void caroInput(BtnEvent ev, bool isRepeat);     void caroTick(uint32_t now);     void caroDraw();
    void memoryReset();   void memoryStartStage(uint8_t stg); void memoryInput(BtnEvent ev, bool isRepeat); void memoryTick(uint32_t now); void memoryDraw();
    void minesReset();    void minesLoadLevel(uint8_t lvl); void minesGenerate(int8_t safeR, int8_t safeC); void minesFlood(int8_t r, int8_t c);
                          void minesInput(BtnEvent ev, bool isRepeat); void minesTick(uint32_t now); void minesDraw();
};
