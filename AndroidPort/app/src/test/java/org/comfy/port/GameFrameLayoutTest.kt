package org.comfy.port

import org.junit.Assert.*
import org.junit.Test

class GameFrameLayoutTest {
    @Test fun mixedFrameCanBeDrawnInDifferentOrderWithoutDuplicatingButtons() {
        // Wire order from GameJni: header, targets, trails, sync lines, buttons,
        // hits. Render order revisits the button section for shadows.
        val packet = FloatArray(95)
        for (i in 3..7) packet[i] = 1f
        packet[32 + 7] = 111f // target x
        packet[44 + 2] = 222f // trail x
        packet[56 + 1] = 333f // sync target x
        packet[76 + 5] = 444f // button x
        packet[85] = 555f     // hit x
        val layout = GameFrameLayout(packet)
        val drawnX = listOf(packet[layout.trails + 2], packet[layout.syncLines + 1],
            packet[layout.buttons + 5], packet[layout.targets + 7],
            packet[layout.hits], packet[layout.buttons + 5])
        assertEquals(listOf(222f, 333f, 444f, 111f, 555f, 444f), drawnX)
    }

    @Test fun emptyAndHitOnlyFramesAreValid() {
        assertEquals(32, GameFrameLayout(FloatArray(32)).hits)
        val hits = FloatArray(62)
        hits[7] = 3f
        assertEquals(32, GameFrameLayout(hits).hits)
    }

    @Test fun rejectsTruncatedAndInvalidCounts() {
        for (bad in listOf(FloatArray(31), FloatArray(33),
            FloatArray(32).also { it[3] = 1f },
            FloatArray(32).also { it[4] = Float.NaN },
            FloatArray(32).also { it[5] = -1f })) {
            try {
                GameFrameLayout(bad)
                fail("Malformed packet accepted")
            } catch (_: IllegalArgumentException) {
            }
        }
    }
}
