#include "TasReplay.h"
#include "VirtualOrder.h"

#include "BML/IBML.h"
#include "BML/IConfig.h"
#include "BML/ILogger.h"

#include <Windows.h>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace {

#if defined(_MSC_VER) && defined(_M_IX86)
// Adapted from the BallanceContactStabilizer and BallanceTurnFix replay mods.
// This applies only to the stock 32-bit Player and matching IVP code.
// Layout used by Ballance's 2002 32-bit physics_RT.dll.
constexpr std::size_t kObjectTypeOffset = 0x04;
constexpr std::size_t kObjectNameOffset = 0x14;
constexpr std::size_t kClientDataOffset = 0xb0;

// In IVP_Mindist construction, this block assigns the two real objects to the
// two embedded IVP_Synapse_Real nodes. The stock code compares client_data
// pointers, so process-dependent CK entity addresses can reverse A/B.
constexpr std::size_t kSynapseOrderPatchRva = 0x164bb;
constexpr std::array<unsigned char, 28> kExpectedBytes = {
    0x83, 0x7d, 0x04, 0x03,              // cmp dword ptr [ebp+4], 3
    0x75, 0x10,                          // jne swap
    0x8b, 0x8d, 0xb0, 0x00, 0x00, 0x00, // mov ecx, [ebp+b0]
    0x8b, 0x90, 0xb0, 0x00, 0x00, 0x00, // mov edx, [eax+b0]
    0x3b, 0xca,                          // cmp ecx, edx
    0x73, 0x06,                          // jae no_swap
    0x8b, 0xcf,                          // mov ecx, edi
    0x8b, 0xfb,                          // mov edi, ebx
    0x8b, 0xd9                           // mov ebx, ecx
};

template <typename T>
T ReadObjectField(const void *object, std::size_t offset) {
    return *reinterpret_cast<const T *>(
        static_cast<const unsigned char *>(object) + offset);
}

int ObjectType(const void *object) {
    return ReadObjectField<int>(object, kObjectTypeOffset);
}

const char *ObjectName(const void *object) {
    return ReadObjectField<const char *>(object, kObjectNameOffset);
}

CKObject *ClientObject(const void *object) {
    return ReadObjectField<CKObject *>(object, kClientDataOffset);
}

CK_ID StableObjectId(const void *object) {
    CKObject *client = object ? ClientObject(object) : nullptr;
    return client ? client->GetID() : 0;
}

int CompareStableIdentity(const void *left, const void *right) {
    const CK_ID left_id = StableObjectId(left);
    const CK_ID right_id = StableObjectId(right);
    if (left_id != right_id) return left_id < right_id ? -1 : 1;

    const char *left_name = left ? ObjectName(left) : nullptr;
    const char *right_name = right ? ObjectName(right) : nullptr;
    if (left_name && right_name) {
        const int name_order = std::strcmp(left_name, right_name);
        if (name_order != 0) return name_order < 0 ? -1 : 1;
    } else if (left_name != right_name) {
        return left_name ? 1 : -1;
    }

    // Normal Ballance physical entities have unique CK IDs. If the engine
    // supplies an internal object with neither a CK ID nor a distinct name,
    // retain the incoming relation instead of inventing an unstable fallback.
    return 0;
}

extern "C" bool __cdecl ShouldSwapStableSynapses(void *first, void *second) {
    if (!first || !second) return false;

    // Preserve the stock type rule. At the patched site, second is already
    // known to be type 3; a non-type-3 first object always swaps the nodes.
    if (ObjectType(first) != 3) return true;
    return CompareStableIdentity(first, second) < 0;
}

// The x86 game supplies EBP and EAX as the two objects and EDI and EBX
// as the two synapses. Preserve the other registers across this comparison.
extern "C" __declspec(naked) void StableSynapseOrderBridge() {
    __asm {
        push eax
        push ecx
        push edx
        push eax
        push ebp
        call ShouldSwapStableSynapses
        add esp, 8
        test al, al
        jz no_swap
        mov ecx, edi
        mov edi, ebx
        mov ebx, ecx
    no_swap:
        pop edx
        pop ecx
        pop eax
        ret
    }
}

bool BytesEqual(const unsigned char *address,
                const std::array<unsigned char, 28> &bytes) {
    return std::memcmp(address, bytes.data(), bytes.size()) == 0;
}

bool WriteExecutableBytes(unsigned char *address,
                          const std::array<unsigned char, 28> &bytes) {
    DWORD old_protection = 0;
    if (!VirtualProtect(address, bytes.size(), PAGE_EXECUTE_READWRITE,
                        &old_protection)) {
        return false;
    }
    std::memcpy(address, bytes.data(), bytes.size());
    FlushInstructionCache(GetCurrentProcess(), address, bytes.size());
    DWORD ignored = 0;
    return VirtualProtect(address, bytes.size(), old_protection, &ignored) != FALSE;
}

void BuildCallPatch(unsigned char *patch_address,
                    std::array<unsigned char, 28> &patch) {
    patch.fill(0x90);
    patch[0] = 0xe8; // call rel32 StableSynapseOrderBridge
    // rel32 is a wrapping difference on the supported Win32 target.
    static_assert(sizeof(std::uintptr_t) == 4);
    const auto relative = reinterpret_cast<std::uintptr_t>(&StableSynapseOrderBridge) -
                          (reinterpret_cast<std::uintptr_t>(patch_address) + 5u);
    std::memcpy(patch.data() + 1, &relative, sizeof(relative));
}

constexpr unsigned short kPrecision = 0x0300;

unsigned short ReadControl() {
    unsigned short control = 0;
    __asm { fnstcw control }
    return control;
}

void WriteControl(unsigned short control) {
    __asm { fldcw control }
}
#endif

bool Named(CKBehavior *behavior, const char *name) {
    return behavior && behavior->GetName() && std::strcmp(behavior->GetName(), name) == 0;
}

// After an unpause during a transformation, Hit Sounds can attach its
// listeners to the outgoing body again. Stop each one before IVP destroys it.
// Executing a second behavior through CKBehavior::Execute here would re-enter
// the scheduler while the Physicalize behavior is still running.
bool StopHitListener(CKContext &ctx, CKBehavior &block, CK3dEntity *target) {
    if (!Named(&block, "PhysicsCollDetection") || !Named(block.GetParent(), "Hit Sounds") ||
        block.GetTarget() != target || !block.IsActive() || block.GetInputCount() != 2 ||
        block.GetOutputCount() != 1 || block.GetLocalParameterCount() != 2)
        return false;

    auto *local = block.GetLocalParameter(0);
    const auto run = block.GetFunction();
    void *handle = nullptr;
    if (!run || !local || !local->GetName() || std::strcmp(local->GetName(), "IVP_Handle") != 0 ||
        local->GetDataSize() != sizeof(handle) ||
        block.GetLocalParameterValue(0, &handle) != CK_OK || !handle)
        return false;

    CKBehaviorContext call;
    call.Behavior = &block;
    call.Context = &ctx;
    call.DeltaTime = 0.f;
    call.CurrentLevel = ctx.GetCurrentLevel();
    call.CurrentScene = ctx.GetCurrentScene();
    call.CurrentRenderContext = ctx.GetPlayerRenderContext();
    call.ParameterManager = ctx.GetParameterManager();
    call.MessageManager = ctx.GetMessageManager();
    call.AttributeManager = ctx.GetAttributeManager();
    call.TimeManager = ctx.GetTimeManager();
    call.CallbackMessage = 0;
    call.CallbackArg = nullptr;

    const CKBOOL on = block.IsInputActive(0);
    const CKBOOL off = block.IsInputActive(1);
    const CKBOOL output = block.IsOutputActive(0);
    block.ActivateInput(0, FALSE);
    block.ActivateInput(1, TRUE);
    run(call);
    const bool stopped = block.GetLocalParameterValue(0, &handle) == CK_OK && !handle;
    if (stopped)
        block.Activate(FALSE);
    block.ActivateInput(0, on);
    block.ActivateInput(1, off);
    block.ActivateOutput(0, output);
    return stopped;
}

unsigned StopHitSounds(CKContext &ctx, CKBehavior &script, CK3dEntity *target) {
    unsigned count = 0;
    for (int i = 0; i < script.GetSubBehaviorCount(); ++i) {
        auto *child = script.GetSubBehavior(i);
        if (!child)
            continue;
        if (child->GetSubBehaviorCount() > 0)
            count += StopHitSounds(ctx, *child, target);
        else if (StopHitListener(ctx, *child, target))
            ++count;
    }
    return count;
}

float *TurnDuration(CKBehavior *block) {
    if (!Named(block, "Bezier Progression") || !Named(block->GetParent(), "Cam Navigation") ||
        block->GetInputParameterCount() < 1)
        return nullptr;
    auto *pin = block->GetInputParameter(0);
    if (!pin || pin->GetGUID() != CKPGUID_TIME)
        return nullptr;
    return static_cast<float *>(block->GetInputParameterReadDataPtr(0));
}

} // namespace

void TasReplay::InitConfig(IConfig &config) {
    config.SetCategoryComment("Replay", "Settings applied when starting a TAS recording or playback.");
    auto flag = [&config](const char *name, bool initial, const char *comment) {
        IProperty *p = config.GetProperty("Replay", name);
        p->SetComment(comment);
        p->SetDefaultBoolean(initial);
    };
    flag("Enabled", true, "Enable deterministic replay fixes while recording or playing.");
    flag("VirtualCK", true, "Normalize module activation for a cold start with BML+ 0.3.14.");
    flag("StableContacts", true, "Order movable contacts by CK object ID.");
    flag("ResetPlayerForces", true, "Clear input handles and detach hit sounds when removing the player body.");
    flag("GuardPrecision", true, "Preserve the normal Player x87 precision during replay.");
    flag("LosslessTurns264", false, "Use 249 ms quarter turns and exact axes for 264 Hz recordings.");
}

void TasReplay::Begin(IBML &bml, ILogger &logger, IConfig &config) {
    End();
    const auto flag = [&config](const char *key) {
        return config.GetProperty("Replay", key)->GetBoolean();
    };
    if (!flag("Enabled"))
        return;
    m_ResetForces = flag("ResetPlayerForces");
    m_Precision = flag("GuardPrecision");
    m_Lossless = flag("LosslessTurns264");
    if (flag("VirtualCK"))
        VirtualOrder::Begin(*bml.GetCKContext(), logger);
    m_BML = &bml;
    m_Logger = &logger;
    m_Corrections = m_Releases = m_Turns = 0;
    if (flag("StableContacts"))
        InstallContacts();
#if defined(_MSC_VER) && defined(_M_IX86)
    m_OriginalPrecision = ReadControl() & kPrecision;
    CheckPrecision();
#endif
    logger.Info("TAS replay active. CK order %d, reset input forces %d, x87 guard %d, lossless 264 Hz %d.",
                int(m_ContactSite != nullptr), int(m_ResetForces), int(m_Precision), int(m_Lossless));
}

void TasReplay::InstallContacts() {
#if defined(_MSC_VER) && defined(_M_IX86)
    HMODULE module = GetModuleHandleW(L"physics_RT.dll");
    if (!module) {
        m_Logger->Warn("TAS contact order unavailable without physics_RT.dll.");
        return;
    }
    auto *site = reinterpret_cast<unsigned char *>(module) + kSynapseOrderPatchRva;
    MEMORY_BASIC_INFORMATION page{};
    if (VirtualQuery(site, &page, sizeof(page)) != sizeof(page) || page.AllocationBase != module ||
        page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
        static_cast<unsigned char *>(page.BaseAddress) + page.RegionSize < site + kExpectedBytes.size() ||
        !BytesEqual(site, kExpectedBytes)) {
        m_Logger->Warn("TAS contact order skipped. Unsupported or already modified physics_RT.dll.");
        return;
    }
    BuildCallPatch(site, m_ContactBytes);
    const bool installed = WriteExecutableBytes(site, m_ContactBytes);
    if (BytesEqual(site, m_ContactBytes))
        m_ContactSite = site;
    if (!installed || !m_ContactSite)
        m_Logger->Warn("Could not complete the TAS contact-order installation.");
#else
    m_Logger->Warn("TAS contact order is only supported on MSVC x86.");
#endif
}

void TasReplay::RestoreContacts() {
#if defined(_MSC_VER) && defined(_M_IX86)
    if (!m_ContactSite)
        return;
    if (BytesEqual(m_ContactSite, m_ContactBytes)) {
        if (!WriteExecutableBytes(m_ContactSite, kExpectedBytes))
            m_Logger->Warn("Could not restore the original contact order.");
    } else {
        m_Logger->Warn("Contact order changed during playback. Preserving the current code.");
    }
    m_ContactSite = nullptr;
#endif
}

void TasReplay::CheckPrecision() {
#if defined(_MSC_VER) && defined(_M_IX86)
    if (!m_BML || !m_Precision)
        return;
    const auto cw = ReadControl();
    if ((cw & kPrecision) == kPrecision)
        return;
    WriteControl(static_cast<unsigned short>(cw | kPrecision));
    ++m_Corrections;
#endif
}

void TasReplay::Start() {
    if (!m_BML)
        return;
    VirtualOrder::Loaded();
    m_Watching = m_Lossless;
    m_Respawning = m_Snapped = m_HaveAxes = false;
    if (m_Watching)
        SetTurnDuration();
}

void TasReplay::Finish() {
    m_Watching = false;
}

void TasReplay::BallOff() {
    m_Respawning = m_Watching;
}

void TasReplay::OnProcess() {
    if (!m_BML)
        return;
    CheckPrecision();
    VirtualOrder::Update();
    if (m_Watching)
        UpdateCamera();
}

void TasReplay::End() {
    if (!m_BML)
        return;
    m_Watching = false;
    RestoreTurnDuration();
    VirtualOrder::End();
    RestoreContacts();
#if defined(_MSC_VER) && defined(_M_IX86)
    if (m_Precision) {
        const auto cw = ReadControl();
        if ((cw & kPrecision) == kPrecision && m_OriginalPrecision != kPrecision)
            WriteControl(static_cast<unsigned short>((cw & ~kPrecision) | m_OriginalPrecision));
    }
#endif
    m_Logger->Info("TAS replay ended. Cleared %u force handles, corrected x87 %u times, snapped %u turns.",
                   m_Releases, m_Corrections, m_Turns);
    m_BML = nullptr;
    m_Logger = nullptr;
}

void TasReplay::BeforeRemove(CK3dEntity *target) {
    if (!m_BML || !m_ResetForces || !target)
        return;
    auto *current = m_BML->GetArrayByName("CurrentLevel");
    if (!current || current->GetRowCount() < 1 || current->GetColumnCount() < 2 ||
        current->GetElementObject(0, 1) != target)
        return;
    if (auto *sound = m_BML->GetScriptByName("Sound_Manager")) {
        const auto count = StopHitSounds(*m_BML->GetCKContext(), *sound, target);
        if (count)
            m_Logger->Info("TAS detached %u outgoing ball sound listeners.", count);
    }
    auto *script = m_BML->GetScriptByName("Gameplay_Ingame");
    if (!script)
        return;
    for (int s = 0; s < script->GetSubBehaviorCount(); ++s) {
        auto *nav = script->GetSubBehavior(s);
        if (!Named(nav, "Ball Navigation"))
            continue;
        for (int i = 0; i < nav->GetSubBehaviorCount(); ++i) {
            auto *force = nav->GetSubBehavior(i);
            if (!Named(force, "SetPhysicsForce") || force->GetInputCount() != 2 ||
                force->GetLocalParameterCount() != 1 || force->GetTarget() != target)
                continue;
            auto *local = force->GetLocalParameter(0);
            if (!local || local->GetDataSize() != sizeof(void *))
                continue;
            void *handle = nullptr;
            if (force->GetLocalParameterValue(0, &handle) != CK_OK || !handle)
                continue;
            // CK destroys the controller with the body. Only its reference
            // in the input graph must be cleared before the next key-up.
            void *empty = nullptr;
            force->SetLocalParameterValue(0, &empty, sizeof(empty));
            if (force->GetLocalParameterValue(0, &handle) == CK_OK && !handle)
                ++m_Releases;
        }
        return;
    }
}

void TasReplay::SetTurnDuration() {
    CKContext *ctx = m_BML->GetCKContext();
    const auto *ids = ctx->GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < ctx->GetObjectsCountByClassID(CKCID_BEHAVIOR); ++i) {
        auto *block = static_cast<CKBehavior *>(ctx->GetObject(ids[i]));
        auto *ms = TurnDuration(block);
        if (ms && *ms == 250.f) {
            m_TurnBehavior = ids[i];
            *ms = 249.f;
            m_Logger->Info("TAS Cam Navigation quarter turn duration set to 249 ms.");
            return;
        }
    }
    if (!m_TurnBehavior) {
        m_Watching = false;
        m_Logger->Warn("TAS 264 Hz turn setting unavailable in this camera graph.");
    }
}

void TasReplay::RestoreTurnDuration() {
    if (!m_TurnBehavior)
        return;
    auto *obj = m_BML->GetCKContext()->GetObject(m_TurnBehavior);
    if (obj && obj->GetClassID() == CKCID_BEHAVIOR) {
        auto *ms = TurnDuration(static_cast<CKBehavior *>(obj));
        if (ms && *ms == 249.f)
            *ms = 250.f;
    }
    m_TurnBehavior = 0;
}

void TasReplay::UpdateCamera() {
    auto *ref = m_BML->Get3dEntityByName("Cam_OrientRef");
    if (!ref)
        return;
    auto m = ref->GetWorldMatrix();
    // Preserve any turn that completes between BallOff and the hierarchy
    // reset. Only the restored spawn camera starts a new reference basis.
    if (m_Respawning) {
        auto *mf = m_BML->Get3dEntityByName("Cam_MF");
        auto *target = m_BML->Get3dEntityByName("Cam_Target");
        if (mf && target) {
            const auto &a = mf->GetWorldMatrix();
            const auto &b = target->GetWorldMatrix();
            bool restored = true;
            for (int j = 0; j < 3; ++j)
                restored &= std::abs(a[3][j] - b[3][j]) < 0.0001f;
            if (restored)
                m_HaveAxes = m_Snapped = m_Respawning = false;
        }
    }
    if (m_HaveAxes) {
        const float cross = m[2][0] * m_Axes[0][0] + m[2][2] * m_Axes[0][2];
        if (std::abs(std::abs(cross) - 1.f) < 0.001f) {
            const float sign = cross > 0.f ? 1.f : -1.f;
            for (int j = 0; j < 3; ++j) {
                m[0][j] = -sign * m_Axes[2][j];
                m[1][j] = m_Axes[1][j];
                m[2][j] = sign * m_Axes[0][j];
            }
            m_Snapped = true;
            ++m_Turns;
        } else if (m_Snapped) {
            const float dot = m[2][0] * m_Axes[2][0] + m[2][2] * m_Axes[2][2];
            if (std::abs(dot - 1.f) < 0.001f) {
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        m[i][j] = m_Axes[i][j];
            } else {
                m_Snapped = false;
            }
        }
        if (m_Snapped)
            ref->SetWorldMatrix(m);
    }
    m_Axes = m;
    m_HaveAxes = true;
}
