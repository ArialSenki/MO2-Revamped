"""The BAIN wizard's window: a question of a loop asked again after Back took
its page off the stack gets that page back."""

from __future__ import annotations

import unittest

from installer_wizard import dialog

from test_wizard_dialog import SUBS
from wizard_rig import Rig


class LoopedQuestion(unittest.TestCase):
    def test_a_page_taken_off_the_stack_by_back_comes_back(self):
        script = ('SelectOne "Start", "A", "", "", "B", "", ""\n'
                  '    Case "A"\n'
                  '    Case "B"\n'
                  'EndSelect\n'
                  'While True\n'
                  '    SelectOne "Again?", "Yes", "", "", "No", "", ""\n'
                  '        Case "Yes"\n            Break\n'
                  '        Case "No"\n            SelectSubPackage "00 Core"\n            Return\n'
                  '    EndSelect\n'
                  'EndWhile\n')
        rig = Rig(script, SUBS)
        start = rig.page()
        rig.choose("A")
        again = rig.next()
        self.assertIsInstance(again, dialog.SelectPage)
        self.assertIs(rig.back(), start)
        self.assertEqual(rig.dialog._stack.indexOf(again), -1)
        # the same question, asked once more: its page returns with its choice
        self.assertIs(rig.next(), again)
        rig.choose("No")
        self.assertIsInstance(rig.next(), dialog.CompletePage)
