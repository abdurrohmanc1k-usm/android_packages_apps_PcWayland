package org.lineageos.pcwayland.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class WindowSnapTest {
    private val display = Bounds(0, 0, 1920, 1080)
    // Status bar on top (48 px), taskbar at the bottom (60 px).
    private val work = Bounds(0, 48, 1920, 1020)
    private val edge = 66

    private fun snap(x: Float, y: Float, edges: Int = 0) = WindowSnap.targetFor(edges, x, y, display, work, edge)

    @Test
    fun theLeftEdgeTakesTheLeftHalfOfTheWorkArea() {
        assertEquals(WindowSnap.Target.Half(Bounds(0, 48, 960, 1020)), snap(10f, 500f))
    }

    @Test
    fun theRightEdgeTakesTheRightHalfOfTheWorkArea() {
        assertEquals(WindowSnap.Target.Half(Bounds(960, 48, 1920, 1020)), snap(1915f, 500f))
    }

    @Test
    fun aPointerBeyondTheEdgeStillSnaps() {
        assertEquals(WindowSnap.Target.Half(Bounds(0, 48, 960, 1020)), snap(-5f, 500f))
    }

    @Test
    fun theTopCenterMaximizes() {
        assertEquals(WindowSnap.Target.Maximize, snap(960f, 3f))
    }

    @Test
    fun theTopOutsideTheCenterFifthDoesNotMaximize() {
        assertNull(snap(500f, 3f))
    }

    @Test
    fun aCornerGoesToTheSideLikeTheShell() {
        assertEquals(WindowSnap.Target.Half(Bounds(0, 48, 960, 1020)), snap(10f, 3f))
    }

    @Test
    fun theMiddleOfTheDisplayDoesNothing() {
        assertNull(snap(960f, 500f))
    }

    @Test
    fun justInsideTheEdgeWidthSnapsAndOutsideDoesNot() {
        assertEquals(WindowSnap.Target.Half(Bounds(0, 48, 960, 1020)), snap(65f, 500f))
        assertNull(snap(66f, 500f))
    }

    @Test
    fun aResizeNeverSnaps() {
        assertNull(snap(10f, 500f, edges = WindowDrag.EDGE_RIGHT))
    }

    @Test
    fun theWorkAreaOffsetIsKept() {
        val shifted = Bounds(80, 0, 1920, 1080)
        val target = WindowSnap.targetFor(0, 1900f, 500f, display, shifted, edge)
        assertEquals(WindowSnap.Target.Half(Bounds(1000, 0, 1920, 1080)), target)
    }
}
