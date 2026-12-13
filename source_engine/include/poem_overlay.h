#pragma once
#include "font.h"

namespace zato {
void drawPoem(FontAtlas& font, int poem, float seconds, float eye,
              const std::string& text, bool bottom);
}
