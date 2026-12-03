# MO2 Revamped: builds and runs the organizer's C++ unit tests (not shipped).
# Each test compiles only the organizer sources it tests, against Qt Core and
# the uibase build; nothing of the organizer is linked whole.
#   powershell -ExecutionPolicy Bypass -File run.ps1 [-Out <folder>] [-Asan] [-Qt <msvc2022_64 folder>] [-UibaseBuild <folder with uibase.lib>] [-AllowStale]
# Exit code: 0 when every test passed. -Only <name>[,<name>] runs some of the tests this script
# builds; for any other (see below) it stops and says to use coverage.ps1.
#
# The logic tests that compile many organizer sources and open Qt widgets (shared_test,
# categories_test, moshortcut_test, filerenamer_test, executableslist_test,
# multiprocess_test, env_test, settingsutilities_test, small_test, installdecisions_test,
# downloadlogic_test, downloadmanager_test, installationmanager_test, pluginlist_test,
# modlist_test, settings_test, profile_test, collectionsession_test, nexus_test and wabbajackinstance_test; settings_test runs settings.cpp on ini files
# in a temp folder (the global settings' folder, the credentials' names and the shell call
# that registers nxm links are replaced; widgets on the private desktop) and profile_test
# runs profile.cpp against ModInfo objects made there, the real Settings, a fake game
# plugin and a fake profile host (profilehost.h); both are built with settings.cpp and
# need the private desktop (shell windows are closed by a watcher thread);
# collectionsession_test runs collectionsession.cpp against a fake host (collectiontest_host.h), a fake store, real zip
# archives and replies it drives, needs the archive library and no desktop (MO2R_COL_ONLY=testPremiumRun,testUpdate runs some of its
# scenarios; about 60 s);
# wabbajackinstance_test runs wabbajackinstance.cpp against a fake host (wabbajackinstancehost.h)
# and stand-in Fluent dialogs a timer answers (private desktop);
# wabbajacklist_test and wabbajackinstaller_test read and install .wabbajack files made by wabbajack_testkit.h
# with the real archive library (and, for the installer, libbsarch and DirectXTex; libbsarch.dll is copied next
# to the exe), no desktop; MO2R_WI_ONLY=testZip,testInline runs some scenarios of the installer's;
# processrunner_test runs processrunner.cpp against a fake host (processhost.h) and spawn_test runs spawn.cpp, both
# starting tool.exe (fixtures/fake_tool.cpp), the fixtures' game.exe and this exe, with usvfs, the lock widget, Steam's
# exe and the shell's helper.exe stood in for (private desktop; the dialogs are pressed by text, testdialogs.h);
# loot_test runs loot.cpp against a fake host (loothost.h) whose lootcli is tool.exe printing what lootcli prints through
# the real named pipe, with the report files it writes itself; no LOOT, game or desktop is needed;
# instancemanager_test runs instancemanager.cpp (the instance's data and the manager's paths, not the windows that
# moved to instancesetup.cpp) with the real settings.cpp, fake game plugins and a program folder (the seam
# InstanceManager::setApplicationDirectory) and global settings in the temp folder (private desktop);
# nolvustransfer_test runs nolvustransfer.cpp with the real nolvus.cpp and instancemanager.cpp on Nolvus folders and a
# program folder made in the temp folder: copies, moves, in-place and linked transfers, every failure and its rollback,
# undo, and the wizard (a stand-in FluentContentDialog driven by a timer; private desktop);
# plugincontainer_test runs plugincontainer.cpp, gamestub.cpp and game_features.cpp against fake plugins of every kind, a fake
# proxy and a fake host (pluginhost.h), the plugins/ folder and plugin-games.json in the temp folder
# (PluginContainer::setApplicationDirectory) and the "plugin failed last time" question answered by button text (private desktop);
# nexus_test runs nexusinterface.cpp, nxmaccessmanager.cpp and nexusoauth.cpp against a server on 127.0.0.1
# that stands in for Nexus' API and OAuth endpoints (NexusOAuthCore::setTestServer, nexustest_net.h), a function
# that plays the browser and a WebSocket server for the SSO sign-in; its credentials use a prefix of their own, it
# needs the uic output of two forms, Qt WebSockets and a version resource (nexus_test.rc), takes about a minute and runs
# on the private desktop (MO2R_NEXUS_ONLY=rateLimits,usedUp runs some of its scenarios);
# wabbajackdownloads_test runs wabbajackdownloads.cpp (the queue that downloads a list's archives) against a fake
# host (wabbajackdownloadhost.h: Nexus' API, the network, the browser, the waits shortened), a server on
# 127.0.0.1 and ManualReply replies it drives; it makes sparse files of a few GB (no disk space) and a folder
# junction, takes about 60 s and needs no desktop (MO2R_WD_ONLY=testCdn,testAdopt runs some scenarios);
# moapplication_test and main_test have moapplication.cpp and main.cpp (main() renamed) as part of their own
# source, with the include guards of moapplication_fakes.h and main_fakes.h keeping the core, the windows and the
# rest of the program out: the start and every way it fails, restarts, messages from other processes, themes and
# what notify() does to events; the diagnostic logs, crash handlers and the "already open" window. Each exe has a
# folder of its own (it writes beside itself); main_test starts itself and a copy of itself named
# ModOrganizer.exe that only shows a window, searched for on the private desktop only;
# commandline_test has commandline.cpp as part of its own source with a stand-in core; `launch` is tested by
# starting this exe, which starts tool.exe or cmd.exe; lootrun_test has lootrun.cpp with a stand-in core, LOOT
# and window;
# modinfo_test runs modinfo.cpp and every kind of ModInfo on mod folders in the temp folder, with the real
# Settings, categories and directory structure; the core, the plugins, the game's features and Nexus are
# stand-ins (modinfo_fakes.h, force-included) and the Recycle Bin is replaced (ModInfo::setRemoveForTest;
# private desktop);
# directoryrefresher_test runs directoryrefresher.cpp with those stand-ins: loose files, real archives, stolen
# files and a refresh that fails (private desktop);
# modlistproxies_test runs modlistsortproxy.cpp and qtgroupingproxy.cpp on a stand-in list and test mods
# (modlistproxies_fakes.h, force-included) under QAbstractItemModelTester (private desktop);
# downloadlist_test runs downloadlist.cpp with the real downloadgroups.cpp and Settings and a stand-in
# download manager (downloadlist_fakes.h, force-included) under QAbstractItemModelTester (private desktop);
# filetreemodel_test runs filetreemodel.cpp and filetreeitem.cpp on real folders and archives read into a real
# directory structure, with a stand-in core (filetreemodel_fakes.h; private desktop);
# sanitychecks_test runs sanitychecks.cpp from a folder of its own, which stands for MO2's: files with
# Zone.Identifier streams, missing files, troublesome DLLs and protected folders (private desktop);
# organizercore_test runs organizercore.cpp with the real settings, profiles, mods, directory refresher,
# virtual file tree and Root copies, and stand-ins for the managers, the lists, the plugins, Nexus, the VFS
# and the windows (organizercore_fakes.h, force-included): it needs libbsarch and the fixtures' programs,
# takes about 90 s on the private desktop, runs from a folder of its own and starts only itself (a copy named
# as one of Steam's helpers too); MO2R_OC_ONLY=queue,planning runs some of its scenarios;
# envshortcut_test makes shortcuts in a Desktop and Start menu in the temp folder (env::setShortcutFolders);
# instancesetup_test runs instancesetup.cpp with real instances and stand-in windows (instancesetup_fakes.h;
# private desktop);
# usvfsconnector_test has usvfsconnector.cpp as part of its own source with a fake usvfs API (nothing is mapped or
# hooked) and stand-in settings; the only process it opens is itself, started as a child that waits (private desktop);
# organizerproxy_test runs organizerproxy.cpp, organizerpluginhost.cpp and the download, mod list, plugin list and
# game feature proxies on a stand-in core (organizerproxy_fakes.h, force-included), with the real game_features.cpp
# and previewgenerator.cpp and fake game, installer and preview plugins;
# listmodels_test runs modlistbypriorityproxy.cpp, pluginlistsortproxy.cpp and modinfodialogconflictsmodels.cpp on
# test mods and stand-ins (listmodels_fakes.h, force-included; private desktop);
# selfupdater_test and selfupdaterdev_test (the same file built as a development version) run selfupdater.cpp with
# GitHub's releases() defined by the test (no network) and the global settings' folder in the temp folder;
# organizerhosts_test runs the other organizer*host.cpp forwarders and profilehost.cpp over stand-ins
# (organizerhosts_fakes.h, force-included): the shell is caught, only data: addresses are fetched, nothing goes to the
# Recycle Bin and the only program started is the fixtures' tool.exe (private desktop);
# gamestub_test runs gamestub.cpp with the fixtures' game plugin DLL (built by coverage.ps1 for it);
# envshell_test has envshell.cpp as part of its own source: the shell's context menu of temp files is made and
# shown but nothing in it is chosen, and commands run only on a fake IContextMenu (private desktop);
# quickui_test has quickui.cpp as part of its own source and runs the Instances, summary row and theme question
# bridges with stand-in QML (fixtures/quickui) and a stand-in Instances window (quickui_fakes.h), drawn in software
# on Qt's offscreen platform; what is read once per run runs in children of the exe;
# smallui_test runs copyeventfilter.cpp, filedialogmemory.cpp, shared/utilapp.cpp and testeruitrace.cpp on the
# offscreen platform (its own clipboard) with a stand-in settings and main window (smallui_fakes.h); while the file
# dialogs run, HKEY_CURRENT_USER is a private hive in the temp folder;
# windowfit_test runs dialogplacement.cpp and screenfitter.cpp on the offscreen platform with two screens it
# describes in a file; usertheme_test runs usertheme.cpp on themes in the temp folder, with a temp folder of its own;
# transfersaves_test has transfersavesdialog.cpp as part of its own source (the shell's copy and move are
# stand-ins) with a fake game and a stand-in profile (transfersaves_fakes.h; private desktop);
# modlistactions_test has modlistviewactions.cpp as part of its own source (the shell's move and open are stand-ins)
# with a stand-in core, lists, Nexus and windows (modlistactions_fakes.h), real files in the temp folder and its own
# registry hive for the color window (private desktop);
# pluginmenu_test has pluginlistcontextmenu.cpp as part of its own source with a stand-in list, view and mods
# (pluginmenu_fakes.h; private desktop, offscreen platform: its own clipboard);
# syncoverwrite_test has syncoverwritedialog.cpp as part of its own source (the Recycle Bin is a stand-in) on a
# real directory structure with a real archive (private desktop);
# profilesdialog_test has profilesdialog.cpp as part of its own source (the Recycle Bin, Explorer, the running
# programs and the shortcuts are stand-ins) over real profiles in the temp folder (private desktop);
# savestab_test has savestab.cpp as part of its own source (the Recycle Bin and Explorer are stand-ins) with a fake
# game, profile, core and main window (fixtures/savestab), real save files and the real folder watcher (private desktop);
# overwriteinfo_test has overwriteinfodialog.cpp as part of its own source (the Recycle Bin and Explorer are
# stand-ins, overwrite_fakes.h) over real files and the real file system model (private desktop);
# downloadlistview_test has downloadlistview.cpp as part of its own source (nothing is opened in Explorer) over the
# real download model and groups with the stand-in download manager of downloadlist_fakes.h (private desktop);
# modmenu_test has modlistcontextmenu.cpp as part of its own source over stand-ins for the mods, the list and its
# commands (modmenu_fakes.h; private desktop, offscreen platform: its own clipboard);
# editexecutables_test has editexecutablesdialog.cpp as part of its own source (Explorer, the file pickers and the
# desktop shortcut are stand-ins) over the real programs list, profiles and settings (private desktop);
# categoriesdialog_test has categoriesdialog.cpp as part of its own source over the real categories and settings on files
# in the temp folder (private desktop, offscreen platform: its own clipboard);
# instancedialog_test has instancemanagerdialog.cpp as part of its own source (the Recycle Bin, Explorer and the folder
# picker are stand-ins) over real instances, settings and desktop shortcuts in the temp folder (private desktop);
# modfiletree_test has modinfodialogfiletree.cpp as part of its own source over real files and the real file system
# model; the Recycle Bin is a folder the files are moved into (modfiletree_fakes.h; private desktop);
# modlistview_test has modlistview.cpp as part of its own source (Explorer is a stand-in) over the real mod list,
# its proxies, delegates and settings, with stand-ins for the core, the profile and the list's commands and menus
# (modlistview_fakes.h, fixtures/modlistview), drawn in software on Qt's offscreen platform (its own cursor and
# clipboard; private desktop); MO2R_MLV_ONLY=markers,mouse runs some of its scenarios;
# modinfotabs_test runs the Optional Plugins, Categories and Notes tabs of the mod information window
# (modinfodialogesps.cpp, modinfodialogcategories.cpp, modinfodialogtab.cpp) over real files, categories and the
# real text editor (modinfotabs_fakes.h, fixtures/modinfotabs; private desktop);
# createinstance_test runs the instance creation wizard (createinstancedialog.cpp, createinstancedialogpages.cpp,
# createinstancedialogui.cpp) with real instances, settings and desktop shortcuts in the temp folder (the program's
# folder is made there with portable.txt) and stand-ins for the plugins and the Nexus sign-in
# (createinstance_fakes.h); its exe has a folder of its own, which an isolated copy copies (private desktop);
# MO2R_CI_ONLY=names,creating runs some of its scenarios;
# textdialogs_test has texteditor.cpp and savetextasdialog.cpp as part of its own source (Explorer and the file
# picker are stand-ins) with queryoverwritedialog.cpp, on real files (private desktop, offscreen platform: its own
# clipboard);
# settingstabs_test has settingsdialogpaths.cpp, settingsdialogworkarounds.cpp and settingsutilities.cpp as part of
# its own source (the file pickers are stand-ins, the Windows credentials are kept in memory) over the real Settings
# and window layout (private desktop);
# settingsdialog_test runs the Settings window (settingsdialog.cpp) with all its pages over the real Settings and
# window layout, with stand-ins for the plugins, Nexus, the categories window, the theme editor, the guide, the
# browser, Explorer and the Recycle Bin (settingsdialog_fakes.h); the Windows credentials are kept in memory and the
# only program started is tool.exe as the download links' helper (private desktop, offscreen platform);
# MO2R_SD_ONLY=theme,cache runs some of its scenarios;
# revampedguide_test has revampedguide.cpp as part of its own source (the browser is a stand-in; fixtures\guide
# stands in for the main window's header) and reads settingsdialog.ui for the page names (private desktop,
# offscreen platform);
# fluentdialogs_test runs fluentdialogs.cpp, fluentchoices.cpp and themeeditordialog.cpp on themes in the temp
# folder, with the global settings in memory and a stand-in Qt Quick theme question (private desktop, Windows' own
# platform);
# fluentdashboard_test runs fluentdashboard.cpp (the main window's game bar and summary row) on real files with
# stand-ins for the mods, the profile, the mod list, the core and the window's controls (dashboard_fakes.h,
# fixtures\dashboard; private desktop, offscreen platform);
# modinfodialog_test has modinfodialog.cpp and modinfodialogimages.cpp as part of its own source (Explorer and the
# browser are stand-ins) with the real Notes page over real files and pictures; the core, the mods and the other
# pages are stand-ins (modinfodialog_fakes.h; private desktop, offscreen platform);
# forcedload_test has forcedloaddialog.cpp and forcedloaddialogwidget.cpp as part of its own source (the file
# pickers, Explorer and the dialogs' frame are stand-ins; private desktop, offscreen platform);
# pluginlistview_test has pluginlistview.cpp as part of its own source over stand-ins for the lists, the core, the
# menu and LOOT (pluginlistview_fakes.h, fixtures/pluginlistview; private desktop, offscreen platform);
# problemsdialog_test has problemsdialog.cpp as part of its own source (the browser is a stand-in) with stand-ins
# for the plugin container, the settings and the game (private desktop, offscreen platform: its own clipboard);
# loglist_test has loglist.cpp as part of its own source (Explorer, the console and the core are stand-ins), with
# the real logger, Tester mode and log file in the temp folder (private desktop, offscreen platform);
# lootdialog_test has lootdialog.cpp as part of its own source over stand-ins for Qt WebEngine, the LOOT run and the
# core (lootdialog_fakes.h, fixtures/lootdialog); no web engine starts and no address is opened (private desktop,
# offscreen platform);
# aboutdialog_test has aboutdialog.cpp as part of its own source (the browser is a stand-in) with license files it
# writes beside its exe (private desktop, offscreen platform);
# statusbar_test has statusbar.cpp as part of its own source with stand-ins for the core, the instances, the
# settings and the main window (fixtures/statusbar; private desktop, offscreen platform);
# filterlist_test runs filterlist.cpp over the real categories and settings on files in the temp folder, with
# stand-ins for the mods, the core and the categories window (filterlist_fakes.h, fixtures/filterlist; private
# desktop, offscreen platform);
# nexustab_test has modinfodialognexus.cpp as part of its own source (the browser is a stand-in) over the real form,
# tab base and BBCode, with stand-ins for Qt WebEngine, the mod, the core and the games (nexustab_fakes.h); no web
# engine starts and no address is opened (private desktop, offscreen platform);
# messagedialog_test has messagedialog.cpp (the notices) as part of its own source; the system's sound is a stand-in
# and the screen reader's alert is only counted (private desktop, offscreen platform);
# updatenotice_test has updatenoticedialog.cpp as part of its own source (the browser is a stand-in) with a stand-in
# for the settings; no address is opened (private desktop, offscreen platform);
# listdialog_test has listdialog.cpp as part of its own source with a stand-in for the settings (private desktop,
# offscreen platform);
# previewdialog_test has previewdialog.cpp as part of its own source with stand-ins for the settings and the dialogs'
# frame (private desktop, offscreen platform);
# fluentmotion_test has fluentmotion.cpp (the animations) as part of its own source (Windows' "Animation effects" is a
# stand-in, the screen's rate is changed through Qt's own events; about 30 s) and runmenubutton_test the Run button
# (runmenutoolbutton.h) with synthetic mouse events (both private desktop, offscreen platform);
# fluentwidgets_test runs the shared Fluent pieces (Settings rows, the page list, switches, plain headings, the
# game badge) over widgets of its own, and fluenticons_test the icon glyphs drawn from their SVGs and the
# recolored icons with MO2's resources (both private desktop, offscreen platform);
# colortable_test runs colortable.cpp over the real icon delegates, with stand-ins for the settings and the mod list
# (colortable_fakes.h; private desktop, offscreen platform);
# genericicondelegate_test has genericicondelegate.cpp as part of its own source and paints picture files (private
# desktop, offscreen platform);
# downloadstab_test runs downloadstab.cpp over the real downloads list view, model and groups, with stand-ins for the
# download manager and the core (downloadlist_fakes.h, fixtures/downloadstab; private desktop, offscreen platform);
# uilocker_test has uilocker.cpp (the lock while a program runs) as part of its own source, over windows and
# dialogs of its own (private desktop, offscreen platform);
# borderlesswindow_test has borderlesswindow.cpp as part of its own source with stand-ins for the core, the profile,
# the settings and the game, on INI files in the temp folder; its watcher takes the frame off the windows of copies
# of the exe and refuses to run on the user's desktop (about 30 s; private desktop);
# fluentmainwindow_test has fluentmainwindow.cpp (the main window's Fluent layer) as part of its own source with
# stand-ins for the window, the core, the instances and the header (fixtures/fluentmainwindow; private desktop, where
# it finds Windows' icon fonts);
# mainwindow_test has mainwindow.cpp as part of its own source (with fluentmainwindow.cpp, the real form, settings,
# profile, mods and Fluent pieces) and stand-ins for the core, the plugins, the lists, Nexus, the form's own widgets,
# the tabs, the windows it opens and Qt WebEngine (mainwindow_fakes.h, which says how to extend them; fixtures/mainwindow);
# the global settings sit beside a program folder in the temp folder, the shell and the browser are stood in for;
# offscreen (a 1920x1080 screen) on the private desktop, from a folder of its own (MO2R_MW_ONLY=smoke,columnSizer
# runs some sections; more sections in mainwindow_*.inc);
# fluentscrollbar_test runs fluentscrollbar.cpp over scroll bars of its own and reads pictures of what is painted
# (private desktop); fluenttabwidget_test does the same for fluenttabwidget.cpp's tabs (private desktop, offscreen
# platform);
# collectiondialog_test has collectiondialog.cpp as part of its own source over the real session and the fake host
# of collectionsession_test, with stand-ins for Nexus, the core, the settings and the network
# (collectionui_fakes.h); no web address is opened (private desktop, offscreen platform);
# collectionbrowser_test runs collectionbrowser.cpp with the same stand-ins (about 20 s; private desktop,
# offscreen platform);
# wabbajackbrowser_test has wabbajackbrowser.cpp (the gallery of lists) as part of its own source, over a
# network the test answers (about 30 s; private desktop, offscreen platform);
# wabbajackinstall_test has wabbajackdialog.cpp as part of its own source and installs lists made by
# wabbajack_testkit.h into the temp folder, with stand-ins for the core and the instances (private desktop,
# offscreen platform);
# downloadmanager_test takes about 90 s, its server and replies are fake:
# MO2R_DM_ONLY=testList,testPlain runs some of its scenarios; installationmanager_test takes
# about 10 s and needs the archive library, MO2R_IM_ONLY=testBasic runs some; pluginlist_test
# and modlist_test run a model under QAbstractItemModelTester with a fake host) are built, run
# on the private desktop and measured by ../coverage.ps1; to run just some of them:
#   powershell -ExecutionPolicy Bypass -File ..\coverage.ps1 -Only organizer -OnlyTests shared_test,env_test -Out <folder>
param(
  [string]$Out = (Join-Path $env:TEMP 'mo2r-cpp-organizer'),
  [string]$Qt = 'D:\mo2build\Qt\6.12.0\msvc2022_64',
  [string]$UibaseBuild = '',   # default: a current uibase build under D:\mo2build (..\builtlib.ps1)
  [switch]$AllowStale,         # use a -UibaseBuild that isn't current for these sources anyway
  [switch]$Asan,
  [string[]]$Only,   # test names to build and run (default: all)
  [string]$VsDevCmd = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat'
)
$ErrorActionPreference = 'Stop'
if ($Only) { $Only = @($Only | ForEach-Object { $_ -split ',' }) }
$here = $PSScriptRoot
$source = (Resolve-Path (Join-Path $here '..\..\..\..')).Path
$src = Join-Path $source 'modorganizer\src'
$uibaseSrc = Join-Path $source 'upstream\modorganizer_super\uibase\src'
$fixtures = Join-Path $Out 'fixtures'

# the tests this script builds, and what each is started with
$runs = @(
  @{ Name = 'collection_names_test'; Args = @((Join-Path $Out 'work-names')) },
  @{ Name = 'download_url_test'; Args = @() },
  @{ Name = 'nexus_oauth_test'; Args = @() },
  @{ Name = 'wabbajack_merge_test'; Args = @((Join-Path $Out 'work-wabbajack-merge')) },
  @{ Name = 'rootlaunch_test'; Args = @($fixtures, (Join-Path $Out 'work-rootlaunch')) },
  @{ Name = 'merge_staging_test'; Args = @((Join-Path $Out 'work-merge')) },
  @{ Name = 'download_drop_test'; Args = @() },
  @{ Name = 'testerevents_test'; Args = @((Join-Path $Out 'work-tester')) },
  @{ Name = 'collection_files_test'; Args = @() },
  @{ Name = 'collection_manifest_test'; Args = @() },
  @{ Name = 'rootcopy_test'; Args = @((Join-Path $Out 'work-rootcopy')) },
  @{ Name = 'deployengine_test'; Args = @((Join-Path $Out 'work-deploy')) },
  @{ Name = 'importpatch_test'; Args = @($fixtures, (Join-Path $Out 'work-importpatch')) },
  @{ Name = 'csv_server_test'; Args = @() },
  @{ Name = 'bbcode_test'; Args = @() },
  @{ Name = 'downloadrules_test'; Args = @() },
  @{ Name = 'installslots_test'; Args = @((Join-Path $Out 'work-installslots')) },
  @{ Name = 'modrules_test'; Args = @() },
  @{ Name = 'pluginorder_test'; Args = @() },
  @{ Name = 'translations_test'; Args = @($source) },
  @{ Name = 'downloadgroups_test'; Args = @((Join-Path $Out 'work-downloadgroups')) }
)
# -Only must not pass by skipping: a test this script doesn't build is an error
$notHere = @($Only | Where-Object { $_ -and ($runs.Name -notcontains $_) })
if ($notHere) {
  $inCoverage = @($notHere | Where-Object { Test-Path (Join-Path $here "$_.cpp") })
  $unknown = @($notHere | Where-Object { $inCoverage -notcontains $_ })
  if ($inCoverage) {
    Write-Host "run.ps1 doesn't build $($inCoverage -join ', '). Use:"
    Write-Host "  ..\coverage.ps1 -Only organizer -OnlyTests $($inCoverage -join ',') -Out <folder>"
  }
  if ($unknown) { Write-Host "there is no organizer test named $($unknown -join ', ')" }
  exit 1
}
. (Join-Path $here '..\builtlib.ps1')
if ($UibaseBuild) {
  # <build>\uibase\src\<config>
  Assert-CurrentLibrary ($UibaseBuild | Split-Path | Split-Path | Split-Path) 'uibase' $source -AllowStale:$AllowStale
} else {
  $UibaseBuild = (Find-CurrentLibraryBuild 'uibase' $source) + '\uibase\src\RelWithDebInfo'
}

# the compiler's environment, once per shell
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  $envText = & cmd.exe /c "set `"PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%`" && `"$VsDevCmd`" -no_logo -arch=amd64 -host_arch=amd64 >nul && set"
  foreach ($line in $envText) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($matches[1])" -Value $matches[2] }
  }
}

New-Item -ItemType Directory -Force $Out | Out-Null
New-Item -ItemType Directory -Force $fixtures | Out-Null

$common = @('/nologo', '/std:c++20', '/EHsc', '/permissive-', '/utf-8', '/MD', '/Zi', '/W3', '/Zc:__cplusplus',
  '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN',
  "/I$Qt\include", "/I$Qt\include\QtCore", "/I$Qt\include\QtGui", "/I$src", "/I$uibaseSrc")
if ($Asan) { $common += '/fsanitize=address' }
$qtCore = "$Qt\lib\Qt6Core.lib"
$uibase = "$UibaseBuild\uibase.lib"

function Build-Test([string]$name, [string[]]$sources, [string[]]$libs) {
  if ($Only -and ($Only -notcontains $name)) { return }
  $obj = Join-Path $Out "obj-$name"
  New-Item -ItemType Directory -Force $obj | Out-Null
  & cl.exe @common "/Fo$obj\\" "/Fd$obj\\" "/Fe$Out\$name.exe" (Join-Path $here "$name.cpp") @sources /link @libs | Out-Host
  if ($LASTEXITCODE -ne 0) { throw "$name didn't build" }
}

# the stand-in game exe and proxy DLL of rootlaunch_test
Push-Location $fixtures
try {
  & cl.exe /nologo /LD /MD "$here\fixtures\fake_proxy.cpp" /Fe:d3d11.dll | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'fake_proxy didn''t build' }
  & cl.exe /nologo /MD "$here\fixtures\fake_game.cpp" /Fe:game.exe d3d11.lib | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'fake_game didn''t build' }
  # the mod's copy of the proxy (returns 42), for importpatch_test
  New-Item -ItemType Directory -Force alt | Out-Null
  Push-Location alt
  try {
    & cl.exe /nologo /LD /MD /DPROXY_RESULT=42 "$here\fixtures\fake_proxy.cpp" /Fe:d3d11.dll | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'alt fake_proxy didn''t build' }
  } finally { Pop-Location }
  # a second proxy, a game that imports both, and a DLL without exports (rootlaunch_test)
  & cl.exe /nologo /LD /MD /DPROXY_FN=ProxyExport2 "$here\fixtures\fake_proxy.cpp" /Fe:dxgi.dll | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'dxgi fake_proxy didn''t build' }
  & cl.exe /nologo /MD "$here\fixtures\fake_game2.cpp" /Fe:game2.exe d3d11.lib dxgi.lib | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'fake_game2 didn''t build' }
  & cl.exe /nologo /LD /MD "$here\fixtures\fake_noexport.cpp" /Fe:noexport.dll | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'fake_noexport didn''t build' }
  # the 32-bit stand-ins of importpatch_test (the x86 toolchain, in a shell of its own)
  & cmd.exe /c "`"$here\fixtures\build_x86.cmd`" `"$here\fixtures`" `"$fixtures`"" | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'the 32-bit fixtures didn''t build' }
} finally { Pop-Location }

Build-Test 'collection_names_test' @("$src\collectionnames.cpp", "$src\collectionfiles.cpp", "$src\collectionmanifest.cpp") @($qtCore, $uibase)
Build-Test 'download_url_test' @("$src\downloadurl.cpp") @($qtCore, $uibase)
Build-Test 'nexus_oauth_test' @("$src\nexusoauthcore.cpp") @($qtCore)
Build-Test 'wabbajack_merge_test' @("$src\wabbajackfiles.cpp", "$src\wabbajackhash.cpp", "$src\collectionfiles.cpp") @($qtCore, $uibase)
Build-Test 'rootlaunch_test' @("$src\rootlaunch.cpp", "$src\rootcopy.cpp", "$src\importpatch.cpp") @($qtCore, 'advapi32.lib', 'user32.lib')
Build-Test 'merge_staging_test' @("$src\mergestaging.cpp") @($qtCore)
Build-Test 'download_drop_test' @("$src\downloaddrop.cpp") @($qtCore)
Build-Test 'testerevents_test' @("$src\testerevents.cpp") @($qtCore)
Build-Test 'collection_files_test' @("$src\collectionfiles.cpp") @($qtCore)
Build-Test 'collection_manifest_test' @("$src\collectionmanifest.cpp", "$src\collectionfiles.cpp") @($qtCore)
Build-Test 'rootcopy_test' @("$src\rootcopy.cpp") @($qtCore, 'advapi32.lib', 'user32.lib')
Build-Test 'deployengine_test' @("$src\deployengine.cpp", "$src\rootcopy.cpp") @($qtCore, 'advapi32.lib', 'user32.lib')
Build-Test 'importpatch_test' @("$src\importpatch.cpp") @($qtCore, 'user32.lib')
Build-Test 'csv_server_test' @("$src\csvbuilder.cpp", "$src\serverinfo.cpp") @($qtCore, $uibase)
Build-Test 'downloadrules_test' @("$src\downloadrules.cpp") @($qtCore)
Build-Test 'installslots_test' @("$src\installslots.cpp") @($qtCore, $uibase)
Build-Test 'modrules_test' @("$src\modrules.cpp") @($qtCore, $uibase)
Build-Test 'pluginorder_test' @() @($qtCore)
Build-Test 'translations_test' @() @($qtCore)
Build-Test 'bbcode_test' @("$src\bbcode.cpp") @($qtCore, $uibase)

# a header with Q_OBJECT goes through moc first
function Invoke-Moc([string]$header) {
  $out = Join-Path $Out ('moc_' + [IO.Path]::GetFileNameWithoutExtension($header) + '.cpp')
  & "$Qt\bin\moc.exe" $header -o $out "-I$src" "-I$Qt\include" "-I$Qt\include\QtCore" | Out-Host
  if ($LASTEXITCODE -ne 0) { throw "moc failed: $header" }
  return $out
}
if (-not $Only -or $Only -contains 'downloadgroups_test') {
  Build-Test 'downloadgroups_test' @("$src\downloadgroups.cpp", (Invoke-Moc "$src\downloadgroups.h")) @($qtCore, $uibase)
}

# Qt and uibase from their own folders
$env:PATH = "$Qt\bin;$UibaseBuild;$env:PATH"
$failed = 0
foreach ($t in $runs) {
  if ($Only -and ($Only -notcontains $t.Name)) { continue }
  & (Join-Path $Out "$($t.Name).exe") @($t.Args) | Out-Host
  if ($LASTEXITCODE -ne 0) { $failed++; Write-Host "$($t.Name) FAILED ($LASTEXITCODE)" }
}
if ($failed -eq 0) { Write-Host 'all organizer tests passed' } else { Write-Host "$failed test program(s) failed" }
exit $failed
