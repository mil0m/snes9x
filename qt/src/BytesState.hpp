#pragma once
#include "corrupt/effect_probe.h"

#include <cstdint>
#include <memory>
#include <string>

// What changing bytes of work RAM does (#114): how far the search is, and the few last tried by themselves.
struct BytesState
{
    bool looking = false;
    size_t settled = 0, of = 0; // of: the bytes the game reads; 0 until that's known
    int looks = 0;              // counts the searches that finished
    std::string news;           // about the last one, when something is to be said
    bool trying = false;        // the selected ones
    std::shared_ptr<const corrupt::FunctionEffect> tried;
    uint32_t tried_first = 0, tried_last = 0;
};
