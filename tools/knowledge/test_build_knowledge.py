#!/usr/bin/env python3
"""Tests for build_knowledge.py's parsing (no network): python3 tools/knowledge/test_build_knowledge.py"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_knowledge as bk  # noqa: E402

PAGE = """{{Spellpage|
| spellname = Asystole
| spellicon = %s
| description = Stops the heart.
| casting_time = 3.00
| duration = 42 Sec
| spell_type = Detrimental
| msg_cast_on_other = Someone clutches their chest.
| msg_wears_off = Your heartbeat resumes.
}}"""


class SpellIcons(unittest.TestCase):
    def test_numbered_and_lettered_icon_ids(self):
        self.assertEqual(bk.spell_icon_id("165"), 165)
        self.assertEqual(bk.spell_icon_id(" 16 "), 16)
        self.assertEqual(bk.spell_icon_id("A"), bk.LETTER_ICON_BASE)
        self.assertEqual(bk.spell_icon_id("E"), bk.LETTER_ICON_BASE + 4)
        self.assertEqual(bk.spell_icon_id("V"), bk.LETTER_ICON_BASE + 21)
        for unknown in ("", "?", "gem_153b", "e", "AB"):
            self.assertIsNone(bk.spell_icon_id(unknown), unknown)

    def test_icon_codes_round_trip(self):
        for code in ["1", "165", "9999"] + [chr(c) for c in range(ord("A"), ord("Z") + 1)]:
            self.assertEqual(bk.icon_code(bk.spell_icon_id(code)), code)

    def test_letters_clear_of_numbered_icons(self):
        # The wiki's numbered spell icons stay well under the letters' range.
        self.assertGreater(bk.LETTER_ICON_BASE, 10000)

    def test_spell_page_icon(self):
        self.assertEqual(bk.parse_spell("Asystole", PAGE % "E")["icon_id"], bk.LETTER_ICON_BASE + 4)
        self.assertEqual(bk.parse_spell("Asystole", PAGE % "165")["icon_id"], 165)
        self.assertIsNone(bk.parse_spell("Asystole", PAGE % "?")["icon_id"])


if __name__ == "__main__":
    unittest.main()
