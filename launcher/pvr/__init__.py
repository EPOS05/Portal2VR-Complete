# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Portal VR Complete - core package."""

APP_NAME = "Portal VR Complete"
__version__ = "6.2.0"
# A code made from the launcher's own files, written by tools/build_release.py (commit it with the release). A release
# that carries the same code has the same launcher, so it isn't reinstalled. Empty: always reinstall.
__build__ = "d5652e28"

# The mod and the launcher live in one repository. Change this single line if the repository is ever renamed or moved;
# the release API URL and the "project on GitHub" link are derived from it.
GITHUB_REPO = "EPOS05/PortalVR-Complete"
GITHUB_URL = f"https://github.com/{GITHUB_REPO}"
GITHUB_RELEASES_API = f"https://api.github.com/repos/{GITHUB_REPO}/releases?per_page=100"
