#pragma once

namespace hp5 {

enum class ChapterJump {
  Unavailable,
  Ready,
  Requested,
  Loading,
};

ChapterJump GetChapterJump();
constexpr unsigned kStoryChapters = 11;
bool ChapterBackupFailed();
unsigned CurrentChapter();
void RequestChapter(unsigned destination);
void ResetChapterJump();

}  // namespace hp5
