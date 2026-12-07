#pragma once

#include "practice/PracticeTypes.h"

namespace isynth::practice {

class AnimeProgressionGenerator {
public:
    // Pure, deterministic generator producing an 8-bar (single progression) or
    // 16-bar (AllAnime) PracticeExercise adapted to config.
    static PracticeExercise generate(const PracticeConfig& config);
};

} // namespace isynth::practice
