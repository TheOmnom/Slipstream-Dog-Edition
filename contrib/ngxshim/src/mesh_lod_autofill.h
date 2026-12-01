#pragma once

namespace mesh_autofill {

using LogFn = void(*)(int level, const char* msg);

void initMeshLodAutofill(LogFn logFn);
void shutdownMeshLodAutofill();

} // namespace mesh_autofill
