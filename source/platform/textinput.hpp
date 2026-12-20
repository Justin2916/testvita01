#pragma once

// The system's text entry: the character's name, a spell's, the journal's search, a barter's offer
#include <cstddef>

enum TextInputKind
{
	TEXT_INPUT_NORMAL,
	TEXT_INPUT_NUMBER,
};

// Shows the system keyboard over the game and waits for it. True: confirmed, the text in out (empty only when notBlank
// is false); false: cancelled
bool textInput(char* out, size_t outSize, const char* hint, const char* initial, TextInputKind kind, int maxChars,
	bool notBlank);
