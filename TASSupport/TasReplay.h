#pragma once

#include "CKAll.h"
#include <array>
#include <cstdint>

class IBML;
class IConfig;
class ILogger;

// Only an active recording or playback owns these changes. End() is idempotent.
class TasReplay final {
public:
    static void InitConfig(IConfig &config);
    void Begin(IBML &bml, ILogger &logger, IConfig &config);
    void Start();
    void BallOff();
    void Finish();
    void OnProcess();
    void CheckPrecision();
    void BeforeRemove(CK3dEntity *target);
    void End();

private:
    void InstallContacts();
    void RestoreContacts();
    void SetTurnDuration();
    void RestoreTurnDuration();
    void UpdateCamera();

    IBML *m_BML = nullptr;
    ILogger *m_Logger = nullptr;
    bool m_ResetForces = false;
    bool m_Precision = false;
    bool m_Lossless = false;
    unsigned char *m_ContactSite = nullptr;
    std::array<unsigned char, 28> m_ContactBytes{};
    unsigned short m_OriginalPrecision = 0;
    unsigned m_Corrections = 0;
    unsigned m_Releases = 0;
    unsigned m_Turns = 0;
    CK_ID m_TurnBehavior = 0;
    VxMatrix m_Axes;
    bool m_Watching = false;
    bool m_Respawning = false;
    bool m_HaveAxes = false;
    bool m_Snapped = false;
};
