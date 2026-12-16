#include "VirtualOrder.h"
#include "CKAll.h"
#include "CKObjectManager.h"
#include "CKBehaviorManager.h"
#include "CKDependencies.h"
#include "BML/ILogger.h"
#include "Hook.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace VirtualOrder {
namespace {
// Cold start, Player 0.3.9 + BML+ 0.3.14, before loading any level.
// This measures objects created by the loader and menu, independent of the map.
constexpr unsigned kBase = 44017;

struct CopyId {
    CK_ID id;
    CK_ID canonical;
    std::string name;
};
struct Change {
    CK_ID id;
    int priority;
    std::string name;
};

struct State {
    CKContext *ctx = nullptr;
    ILogger *log = nullptr;
    unsigned extra = 0;
    unsigned batches = 0;
    std::vector<CopyId> copies;
    std::vector<Change> changes;
};
State state;
Hook<decltype(&CKDependenciesContext::Copy)> copyHook;

bool IsModule(CKObject *object) {
    if (!object || !object->GetName() ||
        !CKIsChildClassOf(object->GetClassID(), CKCID_3DENTITY)) return false;
    const char *s = object->GetName();
    const size_t length = std::strlen(s);
    return (length == 13 || length == 16) && std::strncmp(s, "P_Modul_", 8) == 0 &&
           std::strspn(s + 8, "0123456789") == 2 && std::strncmp(s + 10, "_MF", 3) == 0 &&
           std::strspn(s + 13, "0123456789") == length - 13;
}

CKObjectManager *Objects(CKContext &ctx) {
    return static_cast<CKObjectManager *>(ctx.GetManagerByGuid(OBJECT_MANAGER_GUID));
}

// A shift in template IDs rotates the bucket traversal used by CK to
// allocate copies. Preserve existing tie order within each bucket.
void __fastcall ObserveCopy(CKDependenciesContext *self, void *, CKSTRING suffix) {
    if (!state.ctx || self->m_CKContext != state.ctx)
        return copyHook.InvokeMethodOriginal(self, suffix);
    auto manager = Objects(*state.ctx);
    const auto before = manager->m_ObjectCount;
    const bool fresh = !manager->m_FreeObjectIDs.Size();
    copyHook.InvokeMethodOriginal(self, suffix);
    const auto &map = self->GetDependenciesMap();
    const auto size = map.Size();
    if (!fresh || size <= 0 || size > 65536 || manager->m_ObjectCount - before != size)
        return;

    struct Entry { CK_ID source, target; };
    std::vector<Entry> order;
    order.reserve(size);
    bool found = false;
    for (auto it = map.Begin(); it != map.End(); ++it) {
        if (it.GetKey() <= kBase + state.extra || *it != before + order.size() + 1)
            return;
        order.push_back({it.GetKey(), *it});
        if (IsModule(state.ctx->GetObject(*it))) found = true;
    }
    if (!found) return;
    std::stable_sort(order.begin(), order.end(), [&map](Entry a, Entry b) {
        return map.Index(a.source - state.extra) < map.Index(b.source - state.extra);
    });
    CK_ID projected = before - state.extra;
    for (auto e : order) {
        ++projected;
        auto object = state.ctx->GetObject(e.target);
        if (IsModule(object))
            state.copies.push_back({e.target, projected, object->GetName()});
    }
}

CK_ID Canonical(CKObject &owner) {
    const CK_ID id = owner.GetID();
    const auto name = owner.GetName();
    if (std::strlen(name) == 13)
        return id > kBase + state.extra ? id - state.extra : 0;
    for (const auto &entry : state.copies)
        if (entry.id == id && entry.name == name) return entry.canonical;
    return 0;
}

void Restore() {
    for (const auto &change : state.changes) {
        auto object = state.ctx->GetObject(change.id);
        if (!IsModule(object) || change.name != object->GetName()) continue;
        auto owner = static_cast<CKBeObject *>(object);
        if (owner->GetPriority() == change.priority)
            owner->SetPriority(0);
    }
    state.changes.clear();
}
}

void Begin(CKContext &ctx, ILogger &logger) {
    End();
    auto manager = Objects(ctx);
    if (!manager || manager->m_ObjectCount < kBase || manager->m_FreeObjectIDs.Size()) {
        logger.Info("Virtual CK skipped, unsupported menu allocation state.");
        return;
    }
    if (manager->m_ObjectCount == kBase) return;
    auto ck = GetModuleHandleA("CK2.dll");
    auto copy = ck ? GetProcAddress(ck, "?Copy@CKDependenciesContext@@QAEXPAD@Z") : nullptr;
    if (!copy || !copyHook.Enable(copy, ObserveCopy)) {
        logger.Warn("Virtual CK skipped, dependency copies unavailable.");
        return;
    }
    state.ctx = &ctx;
    state.log = &logger;
    state.extra = manager->m_ObjectCount - kBase;
    logger.Info("Virtual CK extra %u.", state.extra);
}

void Loaded() {
    copyHook.Disable();
    if (state.ctx) state.log->Info("Virtual CK projected %u copies.", unsigned(state.copies.size()));
}

void Update() {
    if (!state.ctx) return;
    Restore();
    auto &pending = state.ctx->GetBehaviorManager()->m_BeObjectNextFrame;
    if (pending.Size() < 2) return;
    struct Item {
        CKBeObject *owner;
        int bucket;
    };
    std::vector<Item> items;
    for (auto it = pending.Begin(); it != pending.End(); ++it) {
        if (*it <= 0) continue;
        auto object = state.ctx->GetObject(it.GetKey());
        if (!IsModule(object)) continue;
        auto owner = static_cast<CKBeObject *>(object);
        const auto id = Canonical(*owner);
        if (!id || owner->GetPriority() != 0) return;
        items.push_back({owner, pending.Index(id)});
    }
    auto earlier = [](const Item &a, const Item &b) { return a.bucket < b.bucket; };
    if (std::is_sorted(items.begin(), items.end(), earlier)) return;
    std::stable_sort(items.begin(), items.end(), earlier);
    for (auto &item : items)
        state.changes.push_back({item.owner->GetID(), -1 - int(state.changes.size()), item.owner->GetName()});
    for (size_t i = 0; i < items.size(); ++i)
        items[i].owner->SetPriority(state.changes[i].priority);
    ++state.batches;
}

void End() {
    copyHook.Disable();
    if (!state.ctx) return;
    Restore();
    state.log->Info("Virtual CK corrected %u batches.", state.batches);
    state = {};
}
}
