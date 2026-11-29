// ButtonState: what a child is sent for panel/keyboard/latch presses, and that a child
// switch (forget) never hands the new child the end of a press it did not see.
import Foundation

@MainActor
func runButtonStateTests() {
    // 1. one source: down, then up
    do {
        var b = ButtonState()
        check(b.set("B", .key, true) == true && b.lit == ["B"], "key down -> B down, lit")
        check(b.set("B", .key, true) == nil, "a second down from the same source sends nothing")
        check(b.set("B", .key, false) == false && b.lit.isEmpty, "key up -> B up")
    }

    // 2. two sources: one down, one up when the last lets go
    do {
        var b = ButtonState()
        check(b.set("A", .key, true) == true, "key presses A")
        check(b.mouseDown("A") == nil, "panel press of a held A sends nothing")
        check(b.set("A", .key, false) == nil && b.lit == ["A"], "key up while the panel holds A sends nothing")
        check(b.mouseUp("A") == false && b.lit.isEmpty, "panel release sends the up")
    }

    // 3. a key held across a child switch: the new child gets no up (it saw no down)
    do {
        var b = ButtonState()
        _ = b.set("B", .key, true)        // B down went to the tool, which exits on it
        b.forget()                        // nextui starts with an empty ring
        check(b.lit.isEmpty, "after a child switch nothing is lit")
        check(b.set("B", .key, false) == nil, "the key-up after the switch is not sent")
        check(b.set("B", .key, true) == true, "the next press is a normal down")
        check(b.set("B", .key, false) == false, "...and up")
    }

    // 4. latches: shown released after a switch, and the swallowed mouse-up is forgotten
    do {
        var b = ButtonState()
        check(b.toggleLatch("SELECT") == true && b.latched == ["SELECT"], "latch -> down, latched")
        check(b.mouseDown("SELECT") == false && b.latched.isEmpty, "click on a latched button releases it")
        check(b.mouseUp("SELECT") == nil, "its mouse-up is swallowed")
        _ = b.toggleLatch("SELECT")
        _ = b.mouseDown("L1")             // panel press held during the switch
        b.forget()
        check(b.latched.isEmpty && b.lit.isEmpty, "a switch shows the latch and the press released")
        check(b.mouseUp("L1") == nil, "the panel release after the switch is not sent")
        check(b.toggleLatch("SELECT") == true, "re-latching after the switch sends a down again")
        check(b.mouseDown("SELECT") == false, "and a click releases it as before")
        check(b.mouseUp("SELECT") == nil, "with its mouse-up swallowed")
        check(b.mouseDown("SELECT") == true && b.mouseUp("SELECT") == false, "then clicks press and release normally")
    }
}
