#pragma once

#include <rex/result.h>

namespace rex::kernel {
class TitleRuntime;
}

namespace rex::ui {
class IUISystem;
}

namespace hp5 {
rex::Result<void> PreparePauseMenu(rex::kernel::TitleRuntime& title, rex::ui::IUISystem& ui,
                                   bool russian);
}
