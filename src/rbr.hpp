#pragma once

// MSVC Win32 ABI for the RBR 1.02 frontend. The virtual order is part of the SDK.
class RbrGame {
public:
    virtual bool StartGame(int map, int car, int weather, int tyre, const char* setup) = 0;
    virtual void WriteGameMessage(const char* text, float duration, float x, float y) = 0;
    virtual void WriteText(float x, float y, const char* text) = 0;
    virtual void DrawBox(unsigned box, float x, float y) = 0;
    virtual void DrawFlatBox(float x, float y, float width, float height) = 0;
    virtual void DrawBlackOut(float x, float y, float width, float height) = 0;
    virtual void DrawSelection(float x, float y, float width, float height) = 0;
    virtual void DrawCarIcon(float x, float y, int car) = 0;
    virtual void SetDrawMode(unsigned mode) = 0;
    virtual void ResetDrawMode(unsigned mode) = 0;
    virtual void SetFont(int font) = 0;
    virtual void SetMenuColor(int color) = 0;
};

class RbrPlugin {
public:
    virtual ~RbrPlugin() = default;
    virtual const char* GetName() = 0;
    virtual void DrawFrontEndPage() = 0;
    virtual void DrawResultsUI() = 0;
    virtual void HandleFrontEndEvents(char key, bool up, bool down, bool left, bool right, bool select) = 0;
    virtual void TickFrontEndPage(float delta) = 0;
    virtual void StageStarted(int map, const char* player, bool falseStart) = 0;
    virtual void HandleResults(float split1, float split2, float finish, const char* player) = 0;
    virtual void CheckPoint(float seconds, int point, const char* player) = 0;
};

using RbrStageStarted = void (__thiscall*)(void*, int, const char*, bool);
using RbrHandleResults = void (__thiscall*)(void*, float, float, float, const char*);
using RbrSaveReplay = int (__thiscall*)(void*, const char*, int, int, int);
