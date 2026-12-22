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


ZONE = '{{Kunark Era}}\n{| class="zoneTopTable"\n! \'\'\' Level of Monsters: \'\'\'\n| 23-38\n|-\n! \'\'\' Adjacent Zones: \'\'\'\n|[[Lake of Ill Omen]], [[Dreadlands]]\n|-\n! \'\'\' Name in /who: \'\'\'\n|%s\n|}'


class ItemFlags(unittest.TestCase):
    def test_flags_with_and_without_commas(self):
        for line in ("MAGIC ITEM LORE ITEM NO DROP", "MAGIC ITEM, Lore Equipped, No Trade", "Lore Equipped, Attunable, Placeable",
                     "No Trade, No Storage, No Destroy", "Lore Equipped, No Trade, QUEST ITEM"):
            self.assertEqual(bk.parse_stats(line + "\nWT: 1.0 Size: SMALL")[1]["flags"], [line])
        for line in ("This is a meal, and a good one", "Slot: HEAD, NECK", "Class: WAR, CLR"):
            self.assertEqual(bk.parse_stats(line)[1]["flags"], [])


class ItemWeight(unittest.TestCase):
    def test_a_typo_in_the_weight_is_no_crash(self):
        for text, weight in (("WT: 2.0.0 Size: SMALL", 2.0), ("WT: 0.1", 0.1), ("WT: .5", 0.5), ("WT: 12", 12.0)):
            self.assertEqual(bk.parse_stats(text)[1].get("weight"), weight)


class ZoneTest(unittest.TestCase):
    def test_long_name_in_who_is_no_short_name(self):
        zs = bk.parse_zone("Tomar's Terrorfields", ZONE % "Tomar's Terrorfields", [])
        self.assertEqual([(z["name"], z["short_name"]) for z in zs], [("Tomar's Terrorfields", "")])
        zs = bk.parse_zone("Dreadlands", ZONE % "dreadlands", [])
        self.assertEqual([(z["name"], z["short_name"]) for z in zs], [("Dreadlands", "dreadlands")])

    def test_unfilled_placeholders_and_trailing_commas_are_dropped(self):
        text = ZONE.replace("|}", "|-\n! Succor/Evacuate:\n| @@SUCCOR@@\n|-\n! Zone Spawn Timer:\n| @@RESPAWN_TIME@@\n"
                            "|-\n! Notable NPCs:\n| Packleader Tomar, Red Eye Jack,\n|}")
        z = bk.parse_zone("Tomar's Terrorfields", text % "Tomar's Terrorfields", [])[0]
        self.assertEqual((z["succor"], z["spawn_timer"], z["npcs"]), ("", "", "Packleader Tomar, Red Eye Jack"))

    def test_old_page_beside_a_revamp_is_pre_revamp(self):
        old = bk.parse_zone("Chardok", ZONE % "chardok", ["Chardok (Pre-Revamp)"])
        new = bk.parse_zone("Chardok (Post-Revamp)", ZONE % "chardok", [])
        other = bk.parse_zone("Dreadlands", ZONE % "dreadlands", [])
        zs = bk.mark_replaced(old + new + other)
        self.assertEqual([z["name"] for z in zs], ["Chardok (Pre-Revamp)", "Chardok (Post-Revamp)", "Dreadlands"])
        self.assertIn("Chardok", zs[0]["aliases"])  # still found by its plain name, as the app expects
        self.assertEqual(zs[0]["page"], "https://eqlwiki.com/Chardok")

    def test_renamed_zone_takes_the_old_ones_map_and_names(self):
        old = bk.parse_zone("Firiona Vie", ZONE % "firiona", ["FV"])
        new = bk.parse_zone("Tomar's Terrorfields", ZONE % "Tomar's Terrorfields", [])
        zs = bk.mark_replaced(old + new)
        self.assertEqual([(z["name"], z["short_name"]) for z in zs],
                         [("Firiona Vie (Pre-Revamp)", "firiona"), ("Tomar's Terrorfields", "firiona")])
        self.assertIn("Firiona Vie", zs[1]["aliases"])
        self.assertIn("FV", zs[1]["aliases"])
        self.assertNotIn("Firiona Vie (Pre-Revamp)", zs[1]["aliases"])
        self.assertEqual(bk.old_pages(zs), {"firiona vie": "firiona vie (pre-revamp)"})
        # Without the old page (the wiki dropped it), the new one is left as it is.
        zs = bk.mark_replaced(bk.parse_zone("Tomar's Terrorfields", ZONE % "Tomar's Terrorfields", []))
        self.assertEqual([(z["name"], z["short_name"]) for z in zs], [("Tomar's Terrorfields", "")])


if __name__ == "__main__":
    unittest.main()
