#pragma once

class CKContext;
class ILogger;

namespace VirtualOrder {
void Begin(CKContext &context, ILogger &logger);
void Loaded();
void Update();
void End();
}
