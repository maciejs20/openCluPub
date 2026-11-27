#pragma once

// Board selection: the only computed include of a board spec.  The build flags
// -DOPENCLU_BOARD=<dir> -DOPENCLU_VARIANT=<id> pick src/bsp/boards/<dir>/board_spec.h, its board
// board_spec::<dir>::kBoard, its module variant board_spec::<dir>::kVariant_<id>, the firmware class that variant
// names (kClass: full, lite, tfbus or gatealarm, docs/architektura.md "Build targets"), its task stack table
// board_spec::<dir>::kStacks, display block board_spec::<dir>::kDisplay and GATE ALARM size block
// board_spec::<dir>::kGateAlarm.  Without the
// flags the build stops.  The class is chosen only here, from the variant (G1): no other file tests it in the
// preprocessor.
//
// Only constants: include from any task (normally through src/bsp/board.h).

#if !defined(OPENCLU_BOARD) || !defined(OPENCLU_VARIANT)
#error "Set -DOPENCLU_BOARD=<board dir in src/bsp/boards/> and -DOPENCLU_VARIANT=<variant id> in platformio.ini."
#endif

#define OPENCLU_BOARD_STR2(x) #x
#define OPENCLU_BOARD_STR(x) OPENCLU_BOARD_STR2(x)
#define OPENCLU_BOARD_PATH(b) OPENCLU_BOARD_STR(b/board_spec.h)
#define OPENCLU_BOARD_CAT2(a, b) a##b
#define OPENCLU_BOARD_CAT(a, b) OPENCLU_BOARD_CAT2(a, b)

#include OPENCLU_BOARD_PATH(OPENCLU_BOARD)
#include "core/experimental_build.h"

namespace board_select
{

// The board, the module variant, the task stack table and the display block chosen by the build flags.
inline constexpr const board_model::BoardDef &kBoard = board_spec::OPENCLU_BOARD::kBoard;
inline constexpr const board_model::Variant &kVariant =
    board_spec::OPENCLU_BOARD::OPENCLU_BOARD_CAT(kVariant_, OPENCLU_VARIANT);
// Index of the class of the variant's firmware in the board's class table.
inline constexpr uint8_t kClassIndex = board_model::class_index(kBoard, kVariant.firmware);
static_assert(kClassIndex < kBoard.class_count, "the board spec has no class for the firmware of OPENCLU_VARIANT");
// The firmware class of the build (features, limits, module families, fixed module set); without the experimental
// build switch RS485 and Modbus are off (board_model::build_class, op. 2026-11-27, Z-991).
inline constexpr board_model::ClassSpec kClass =
    board_model::build_class(kBoard.classes[kClassIndex], experimental_build::kOn);
// The board with that class: what the firmware reads (board::kSpec).
inline constexpr board_model::BoardSpec kSpec = board_model::resolve(kBoard, kClass);
inline constexpr const board_model::StackPlan &kStacks = board_spec::OPENCLU_BOARD::kStacks;
// Display, touch and expander facts of the board (Z-578).
inline constexpr const board_model::DisplayPlan &kDisplay = board_spec::OPENCLU_BOARD::kDisplay;
// GATE ALARM sizes of the board (docs/gate-alarm/alarm.md 6.2).
inline constexpr const board_model::GateAlarmPlan &kGateAlarm = board_spec::OPENCLU_BOARD::kGateAlarm;

} // namespace board_select
