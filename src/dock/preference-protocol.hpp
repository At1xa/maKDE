// Dock 485b9145..., _DSGetBooleanPreference server stub 0x1001195a0.
#pragma once
#include "preference-protocol.h"
namespace dockCompatibility {
constexpr mach_msg_id_t booleanPreferenceMessage = MAK4_DOCK_BOOL_PREF_MSG;
constexpr mach_msg_id_t setBooleanPreferenceMessage = MAK4_DOCK_SET_BOOL_PREF_MSG;
constexpr mach_msg_id_t floatPreferenceMessage = MAK4_DOCK_FLOAT_PREF_MSG;
constexpr mach_msg_id_t setFloatPreferenceMessage = MAK4_DOCK_SET_FLOAT_PREF_MSG;
constexpr mach_msg_id_t orientationPreferenceMessage = MAK4_DOCK_ORIENTATION_PREF_MSG;
constexpr mach_msg_id_t workspaceCountMessage = MAK4_DOCK_WORKSPACE_COUNT_MSG;
using BooleanPreferenceRequest = mak4_dock_bool_pref_req;
using BooleanPreferenceReply = mak4_dock_bool_pref_reply;
using SetBooleanPreferenceRequest = mak4_dock_set_bool_pref_req;
using SetBooleanPreferenceReply = mak4_dock_set_bool_pref_reply;
using FloatPreferenceRequest = mak4_dock_bool_pref_req;
using FloatPreferenceReply = mak4_dock_float_pref_reply;
using SetFloatPreferenceRequest = mak4_dock_set_float_pref_req;
using SetFloatPreferenceReply = mak4_dock_set_bool_pref_reply;
using OrientationPreferenceReply = mak4_dock_orientation_pref_reply;
using WorkspaceCountReply = mak4_dock_workspace_count_reply;
inline bool booleanPreference(uint32_t key, int32_t &value, int32_t &status) {
 return mak4_dock_bool_preference(key, &value, &status) != 0;
}
inline bool setBooleanPreference(uint32_t key, int32_t &status) {
 return mak4_dock_set_bool_preference(key, &status) != 0;
}
}
