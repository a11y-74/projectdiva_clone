package org.comfy.port

import org.junit.Assert.*
import org.junit.Test

class ViewportFitTest {
    @Test fun wideScreenGetsSideBarsWithoutDistortion() {
        val fit = ViewportFit.calculate(2400, 1080)
        assertEquals(ViewportFit(240, 0, 1920, 1080), fit)
        assertEquals(0f, fit.gameX(240f))
        assertEquals(1920f, fit.gameX(2160f))
        assertFalse(fit.contains(239f, 500f))
    }

    @Test fun narrowScreenGetsTopAndBottomBars() {
        val fit = ViewportFit.calculate(1600, 1000)
        assertEquals(ViewportFit(0, 50, 1600, 900), fit)
        assertEquals(0f, fit.gameY(50f))
        assertEquals(1080f, fit.gameY(950f))
    }

    @Test fun exactAspectHasNoBars() {
        assertEquals(ViewportFit(0, 0, 1280, 720), ViewportFit.calculate(1280, 720))
    }

    @Test fun reservedControlRailNeverOverlapsTheGame() {
        val fit = ViewportFit.calculate(2400, 1080, 200)
        assertEquals(ViewportFit(340, 0, 1920, 1080), fit)
        assertFalse(fit.contains(160f, 520f))
        assertEquals(0f, fit.gameX(340f))
    }
}
