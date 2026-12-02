#include "event_journal/network_transitions.hpp"
#include <cstdlib>

namespace {
void require(bool value) { if (!value) std::abort(); }
}

int main()
{
    using namespace event_journal;
    NetworkTransitions transitions(10, 100);
    require(transitions.observe(false, false, 0) == NetworkTransition::None);
    require(transitions.observe(false, false, 1000) == NetworkTransition::None);
    require(transitions.observe(true, false, 1001) == NetworkTransition::None);
    require(transitions.observe(false, false, 1002) == NetworkTransition::None);
    require(transitions.observe(true, false, 1010) == NetworkTransition::None);
    require(transitions.observe(false, false, 1020) == NetworkTransition::None);
    require(transitions.observe(false, false, 1030) == NetworkTransition::Lost);
    require(transitions.observe(false, false, 1040) == NetworkTransition::None);
    require(transitions.observe(true, false, 1041) == NetworkTransition::None);
    require(transitions.observe(true, false, 1051) == NetworkTransition::None);
    require(transitions.observe(true, false, 1130) == NetworkTransition::Restored);
    require(transitions.observe(false, true, 1140) == NetworkTransition::None);
    require(transitions.observe(false, false, 1160) == NetworkTransition::None);
    require(transitions.observe(true, false, 1170) == NetworkTransition::None);
    require(transitions.observe(false, false, 1180) == NetworkTransition::None);
    require(transitions.observe(false, false, 1179) == NetworkTransition::None);
    require(transitions.observe(false, false, 1189) == NetworkTransition::None);
    require(transitions.observe(false, false, 1230) == NetworkTransition::Lost);

    NetworkTransitions recovery(10, 0);
    require(recovery.observe(true, false, 0) == NetworkTransition::None);
    require(recovery.observe(false, false, 1) == NetworkTransition::None);
    require(recovery.observe(false, false, 11) == NetworkTransition::Lost);
    require(recovery.observe(false, true, 12) == NetworkTransition::None);
    require(recovery.observe(true, false, 20) == NetworkTransition::None);
    require(recovery.observe(true, false, 30) == NetworkTransition::Restored);

    NetworkTransitions failed_explicit_transition(10, 0);
    require(failed_explicit_transition.observe(true, false, 0) == NetworkTransition::None);
    require(failed_explicit_transition.observe(false, true, 1) == NetworkTransition::None);
    require(failed_explicit_transition.observe(false, false, 2) == NetworkTransition::None);
    require(failed_explicit_transition.observe(false, false, 12) == NetworkTransition::Lost);
}
