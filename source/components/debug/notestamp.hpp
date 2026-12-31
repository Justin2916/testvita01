#pragma once
// (#42) What the player typed for a "Note this moment", where it is seen first: on the note's picture, across its top,
// and as the note file's second line. It sat at the bottom of the file, under 64 lines of the log, and was missed.

// Your words written across the top of the note's picture (a 24-bit BMP, as Gxm::saveLastFrameHalf writes it) in the
// built-in 8 x 8 font, white on a darkened band, wrapped at spaces. False if the file isn't such a picture or can't be
// written back; the picture is then left as it was.
bool noteStampPicture(const char* bmpPath, const char* text);

// "you said: <text>" (or "you said: (nothing typed)") put in as the file's second line, under the note's title. False
// if the file can't be read or written.
bool noteFileSaid(const char* txtPath, const char* text);
