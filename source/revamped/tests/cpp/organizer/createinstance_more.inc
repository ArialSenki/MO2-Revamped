// MO2 Revamped: more of createinstance_test.cpp (not shipped), which includes this file.

// whether the wizard's connection to Nexus goes with the wizard
void nexusPageGoes()
{
  resetDisk();
  Game alpha("Alpha Game");
  const int made = NexusConnectionUI::made, gone = NexusConnectionUI::destroyed;
  {
    Wizard w({&alpha});
  }
  CHECK(NexusConnectionUI::made == made + 1);
  CHECK(NexusConnectionUI::destroyed == gone + 1);
}
