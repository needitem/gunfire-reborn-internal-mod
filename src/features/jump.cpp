#include "features.h"
#include "settings.h"
#include "../core/log.h"

// CharacterMotionManager is a static class. JumpCount is the number of air jumps left; the game
// decrements it in OnStartJump, so keeping it above zero allows another jump at any time.
namespace {
void* s_jumpCountField = nullptr;
void* s_jumpNumsField = nullptr;
}

void InfiniteJump::Init() {
    if (auto motion = il2::Class(g_ImgCSharp, "", "CharacterMotionManager")) {
        s_jumpCountField = il2cpp_class_get_field_from_name(motion, "JumpCount");
        s_jumpNumsField = il2cpp_class_get_field_from_name(motion, "JumpNums");
    }
    ModLog("[GFR Mod] jump: static fields count=%p nums=%p\n", s_jumpCountField, s_jumpNumsField);
}

void InfiniteJump::Tick() {
    if (!g_InfiniteJump || !s_jumpCountField || !s_jumpNumsField) return;
    int count = 0, nums = 0;
    il2cpp_field_static_get_value(s_jumpCountField, &count);
    il2cpp_field_static_get_value(s_jumpNumsField, &nums);
    int one = 1;
    if (nums < 1) il2cpp_field_static_set_value(s_jumpNumsField, &one);
    if (count < 1) il2cpp_field_static_set_value(s_jumpCountField, &one);
}
