#pragma once

#include <JuceHeader.h>

#include "../Constants.h"

namespace flowermachine
{
    /*  The part of a file a cart plays, in seconds from its beginning.

        Worked out in one place because two sides need the same answer: the engine, to know
        where a voice starts, ends and comes round, and the interface, to show the time left
        and to draw the handles. Seconds rather than frames, since the same preset is opened
        on devices running at different rates.
    */
    struct PlayRegion
    {
        double start = 0.0;
        double end = 0.0;

        double length() const noexcept { return end - start; }

        /** @param start     where the cart was told to begin; 0 is the beginning of the file
            @param end       where it was told to stop; 0 stands for the end of the file
            @param duration  how long the file really is

            A region that makes no sense for this file - another recording relocated onto the
            pad, a value typed into the preset by hand - gives the whole file: a pad that plays
            too much can be stopped, a pad that plays nothing is a hole in the show. */
        static PlayRegion of (double start, double end, double duration) noexcept
        {
            const double from = start > 0.0 ? start : 0.0;
            const double to = end > 0.0 && end < duration ? end : duration;

            // A hair under the minimum still counts: two ends set exactly that far apart come
            // back a rounding error closer.
            if (to - from < MIN_REGION_SECONDS - 1.0e-6)
                return { 0.0, duration };

            return { from, to };
        }
    };
}
