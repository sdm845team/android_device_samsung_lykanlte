/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

/** Keys of the STMPE keypad, named after their Linux key codes, in keypad order. */
enum class KeypadKey(val scanCode: Int) {
    KEY_1(2),
    KEY_2(3),
    KEY_3(4),
    KEY_4(5),
    KEY_5(6),
    KEY_6(7),
    KEY_7(8),
    KEY_8(9),
    KEY_9(10),
    KEY_NUMERIC_STAR(522),
    KEY_0(11),
    KEY_NUMERIC_POUND(523),
    KEY_SEND(231),
    KEY_BACKSPACE(14),
    KEY_HOMEPAGE(172),
    KEY_BACK(158),
    // Samsung KEY_RECENT
    KEY_RECENT(254),
    KEY_UP(103),
    KEY_DOWN(108),
    KEY_LEFT(105),
    KEY_RIGHT(106),
    KEY_SELECT(353),
}
