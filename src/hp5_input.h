#pragma once

#include <string_view>

namespace rex::hid {
class IInputSystem;
}
namespace rex::ui {
class IUISystem;
}
namespace rex::xam {
struct X_INPUT_STATE;
}

namespace rex::kernel {
class TitleRuntime;
}

namespace hp5 {
void PrepareGlyphs(rex::kernel::TitleRuntime& title);
void SelectGlyphs(bool keyboard, bool playstation);
void VibrationChanged(bool enabled);
void PrepareInput(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui);
void UpdateInput(rex::xam::X_INPUT_STATE& state, std::string_view page);
bool UsesMouseAndKeyboard();
bool UsesPlayStation();
}
