"""Baldur's Gate 3: the tools in MO2's Tools menu and the load order check
in MO2's problem list."""

from __future__ import annotations

import mobase

from .diagnose import BG3LoadOrderCheck
from .tools import (
    BG3ToolCheckForLsLibUpdates,
    BG3ToolCheckModioUpdates,
    BG3ToolCompleteModio,
    BG3ToolConvertJsonsToYaml,
    BG3ToolExportSharedProfile,
    BG3ToolImportBG3MMOrder,
    BG3ToolImportSharedProfile,
    BG3ToolLoadOrder,
    BG3ToolReparsePakMetadata,
)


def createPlugins() -> list[mobase.IPlugin]:
    return [
        BG3ToolCheckForLsLibUpdates(),
        BG3ToolReparsePakMetadata(),
        BG3ToolConvertJsonsToYaml(),
        BG3ToolLoadOrder(),
        BG3ToolImportBG3MMOrder(),
        BG3ToolExportSharedProfile(),
        BG3ToolImportSharedProfile(),
        BG3ToolCompleteModio(),
        BG3ToolCheckModioUpdates(),
        BG3LoadOrderCheck(),
    ]
