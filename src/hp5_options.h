#pragma once

#include <rex/result.h>
#include <rex/title.h>

namespace rex::kernel {
class TitleRuntime;
}

namespace hp5 {
void SetDialogueCamera(bool active);
rex::Result<void> PrepareOptions(rex::kernel::TitleRuntime& title, rex::VideoMode video_mode,
                                 bool russian, bool supports_smaa);
}
