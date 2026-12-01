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

// this user may not do `rights` to the folders under `dir` (or to it, without inherit)
void deny(const QString& dir, DWORD rights, DWORD inheritance)
{
  PSID everyone = nullptr;
  ::ConvertStringSidToSidW(L"S-1-1-0", &everyone);
  EXPLICIT_ACCESSW entry     = {};
  entry.grfAccessPermissions = rights;
  entry.grfAccessMode        = DENY_ACCESS;
  entry.grfInheritance       = inheritance;
  entry.Trustee.TrusteeForm  = TRUSTEE_IS_SID;
  entry.Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
  entry.Trustee.ptstrName    = reinterpret_cast<LPWSTR>(everyone);
  std::wstring path          = native(dir).toStdWString();
  PACL old = nullptr, acl = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  ::GetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                          nullptr, &old, nullptr, &descriptor);
  ::SetEntriesInAclW(1, &entry, old, &acl);
  CHECK(::SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                nullptr, nullptr, acl, nullptr) == ERROR_SUCCESS);
  ::LocalFree(acl);
  ::LocalFree(descriptor);
  ::LocalFree(everyone);
}

// the folder's permissions as its parent gives them again
void allow(const QString& dir)
{
  std::wstring path = native(dir).toStdWString();
  ACL empty;
  ::InitializeAcl(&empty, sizeof(empty), ACL_REVISION);
  ::SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT,
                          DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                          nullptr, nullptr, &empty, nullptr);
}

void copyTroubles()
{
  resetDisk();
  instance("Old", "Alpha Game");
  EldenRing ring;
  const QString app  = QCoreApplication::applicationDirPath();
  const QString root = InstanceManager::singleton().isolatedInstancesRootPath();
  kit::write(app + "/copytest/inner/file.txt");
  Answers answers;
  // a folder of the program's that can't be listed isn't copied as an empty one
  Wizard w({&ring});
  isolatedReview(w, "Unlisted");
  CHECK(w.on<cid::ConfirmationPage>());
  answers.buttons = {"OK"};
  deny(app + "/copytest/inner", FILE_LIST_DIRECTORY, NO_INHERITANCE);
  w.ui->next->click();
  allow(app + "/copytest/inner");
  CHECK(w.dlg->isVisible() && !QDir(root + "/Unlisted").exists());
  const QString log = w.ui->creationLog->toPlainText();
  CHECK(log.contains("Could not copy") && log.contains("copytest/inner") &&
        log.contains("The isolated copy could not be completed."));
  QDir(app + "/copytest").removeRecursively();
}
