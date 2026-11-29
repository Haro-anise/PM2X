#include "pc98_script_session_shared.hpp"

// Registration order is source-compatible with R14. Each member registers
// directly into the same nativeApi_ instance and shares one session state.
namespace pm2 {
void Pc98ScriptSession::registerNatives() {
    // Only the source-backed registrations below belong to a retail session.
    registerNativesGraph();
    registerNativesEffects();
    registerNativesText();
    registerNativesEditor();
    registerNativesInputAndMusha();
    registerNativesGameplay();
}
} // namespace pm2
