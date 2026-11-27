#!/usr/bin/env python3
"""
create_xcode_project.py — generates a minimal Xcode project for SmartWatchMac
Run once from the mac/ directory:
    python3 create_xcode_project.py

Requirements: Xcode command-line tools (xcode-select --install).
The generated project opens in Xcode and can be built/run directly.
"""

import os
import uuid
import plistlib
import textwrap

# ---- IDs (deterministic so re-running is idempotent) -------------------------
PROJECT_UUID      = "AA000001000000000000CAFE"
TARGET_UUID       = "AA000002000000000000CAFE"
SOURCES_UUID      = "AA000003000000000000CAFE"
RESOURCES_UUID    = "AA000004000000000000CAFE"
FRAMEWORKS_UUID   = "AA000005000000000000CAFE"
BUILDCFG_DBG_UUID = "AA000006000000000000CAFE"
BUILDCFG_REL_UUID = "AA000007000000000000CAFE"
CFGLIST_PRJ_UUID  = "AA000008000000000000CAFE"
CFGLIST_TGT_UUID  = "AA000009000000000000CAFE"
NATIVE_TGT_UUID   = "AA00000A000000000000CAFE"
GROUP_UUID        = "AA00000B000000000000CAFE"
PRODUCT_UUID      = "AA00000C000000000000CAFE"
BUILDFILE_IDS     = {}   # populated below

SOURCE_FILES = [
    "SmartWatchMacApp.swift",
    "WatchBLEManager.swift",
    "MediaMonitor.swift",
    "MediaRemote.swift",
]
RESOURCE_FILES = [
    "Info.plist",
]

def new_id(name):
    """Stable pseudo-UUID based on the name."""
    import hashlib
    h = hashlib.md5(name.encode()).hexdigest().upper()
    return h[:24]

def main():
    src_dir = os.path.join(os.path.dirname(__file__), "SmartWatchMac")
    proj_dir = os.path.join(os.path.dirname(__file__), "SmartWatchMac.xcodeproj")
    os.makedirs(proj_dir, exist_ok=True)

    file_refs = {}
    build_file_refs = {}
    for f in SOURCE_FILES + RESOURCE_FILES:
        fid = new_id("ref_" + f)
        bid = new_id("build_" + f)
        file_refs[f] = fid
        build_file_refs[f] = bid

    indent = "\t\t"
    tab = "\t"

    pbx = []
    pbx.append("// !$*UTF8*$!")
    pbx.append("{")
    pbx.append(f"{tab}archiveVersion = 1;")
    pbx.append(f"{tab}classes = {{}};")
    pbx.append(f"{tab}objectVersion = 56;")
    pbx.append(f"{tab}objects = {{")
    pbx.append("")

    # PBXBuildFile
    pbx.append(f"{indent}/* Begin PBXBuildFile section */")
    for f in SOURCE_FILES:
        pbx.append(f"{indent}{build_file_refs[f]} /* {f} in Sources */ = {{isa = PBXBuildFile; fileRef = {file_refs[f]} /* {f} */; }};")
    for f in RESOURCE_FILES:
        pbx.append(f"{indent}{build_file_refs[f]} /* {f} in Resources */ = {{isa = PBXBuildFile; fileRef = {file_refs[f]} /* {f} */; }};")
    pbx.append(f"{indent}/* End PBXBuildFile section */")
    pbx.append("")

    # PBXFileReference
    pbx.append(f"{indent}/* Begin PBXFileReference section */")
    for f in SOURCE_FILES:
        pbx.append(f"{indent}{file_refs[f]} /* {f} */ = {{isa = PBXFileReference; lastKnownFileType = sourcecode.swift; name = {f}; path = SmartWatchMac/{f}; sourceTree = SOURCE_ROOT; }};")
    for f in RESOURCE_FILES:
        ftype = "text.plist.xml" if f.endswith(".plist") else "text"
        pbx.append(f"{indent}{file_refs[f]} /* {f} */ = {{isa = PBXFileReference; lastKnownFileType = {ftype}; name = {f}; path = SmartWatchMac/{f}; sourceTree = SOURCE_ROOT; }};")
    pbx.append(f"{indent}{PRODUCT_UUID} /* SmartWatchMac.app */ = {{isa = PBXFileReference; explicitFileType = wrapper.application; includeInIndex = 0; path = SmartWatchMac.app; sourceTree = BUILT_PRODUCTS_DIR; }};")
    pbx.append(f"{indent}/* End PBXFileReference section */")
    pbx.append("")

    # PBXFrameworksBuildPhase
    pbx.append(f"{indent}/* Begin PBXFrameworksBuildPhase section */")
    pbx.append(f"{indent}{FRAMEWORKS_UUID} /* Frameworks */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXFrameworksBuildPhase;")
    pbx.append(f"{indent}{tab}buildActionMask = 2147483647;")
    pbx.append(f"{indent}{tab}files = (")
    pbx.append(f"{indent}{tab});")
    pbx.append(f"{indent}{tab}runOnlyForDeploymentPostprocessing = 0;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXFrameworksBuildPhase section */")
    pbx.append("")

    # PBXGroup
    pbx.append(f"{indent}/* Begin PBXGroup section */")
    pbx.append(f"{indent}{GROUP_UUID} /* SmartWatchMac */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXGroup;")
    pbx.append(f"{indent}{tab}children = (")
    for f in SOURCE_FILES + RESOURCE_FILES:
        pbx.append(f"{indent}{tab}{tab}{file_refs[f]} /* {f} */,")
    pbx.append(f"{indent}{tab}{tab}{PRODUCT_UUID} /* SmartWatchMac.app */,")
    pbx.append(f"{indent}{tab});")
    pbx.append(f"{indent}{tab}name = SmartWatchMac;")
    pbx.append(f"{indent}{tab}sourceTree = \"<group>\";")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXGroup section */")
    pbx.append("")

    # PBXNativeTarget
    pbx.append(f"{indent}/* Begin PBXNativeTarget section */")
    pbx.append(f"{indent}{NATIVE_TGT_UUID} /* SmartWatchMac */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXNativeTarget;")
    pbx.append(f"{indent}{tab}buildConfigurationList = {CFGLIST_TGT_UUID};")
    pbx.append(f"{indent}{tab}buildPhases = (")
    pbx.append(f"{indent}{tab}{tab}{SOURCES_UUID} /* Sources */,")
    pbx.append(f"{indent}{tab}{tab}{RESOURCES_UUID} /* Resources */,")
    pbx.append(f"{indent}{tab}{tab}{FRAMEWORKS_UUID} /* Frameworks */,")
    pbx.append(f"{indent}{tab});")
    pbx.append(f"{indent}{tab}buildRules = ();")
    pbx.append(f"{indent}{tab}dependencies = ();")
    pbx.append(f"{indent}{tab}name = SmartWatchMac;")
    pbx.append(f"{indent}{tab}productName = SmartWatchMac;")
    pbx.append(f"{indent}{tab}productReference = {PRODUCT_UUID};")
    pbx.append(f"{indent}{tab}productType = \"com.apple.product-type.application\";")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXNativeTarget section */")
    pbx.append("")

    # PBXProject
    pbx.append(f"{indent}/* Begin PBXProject section */")
    pbx.append(f"{indent}{PROJECT_UUID} /* Project object */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXProject;")
    pbx.append(f"{indent}{tab}attributes = {{")
    pbx.append(f"{indent}{tab}{tab}BuildIndependentTargetsInParallel = 1;")
    pbx.append(f"{indent}{tab}{tab}LastSwiftUpdateCheck = 1500;")
    pbx.append(f"{indent}{tab}{tab}LastUpgradeCheck = 1500;")
    pbx.append(f"{indent}{tab}}};")
    pbx.append(f"{indent}{tab}buildConfigurationList = {CFGLIST_PRJ_UUID};")
    pbx.append(f"{indent}{tab}compatibilityVersion = \"Xcode 14.0\";")
    pbx.append(f"{indent}{tab}developmentRegion = en;")
    pbx.append(f"{indent}{tab}hasScannedForEncodings = 0;")
    pbx.append(f"{indent}{tab}knownRegions = (en, Base);")
    pbx.append(f"{indent}{tab}mainGroup = {GROUP_UUID};")
    pbx.append(f"{indent}{tab}productRefGroup = {GROUP_UUID};")
    pbx.append(f"{indent}{tab}projectDirPath = \"\";")
    pbx.append(f"{indent}{tab}projectRoot = \"\";")
    pbx.append(f"{indent}{tab}targets = ({NATIVE_TGT_UUID});")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXProject section */")
    pbx.append("")

    # PBXResourcesBuildPhase
    pbx.append(f"{indent}/* Begin PBXResourcesBuildPhase section */")
    pbx.append(f"{indent}{RESOURCES_UUID} /* Resources */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXResourcesBuildPhase;")
    pbx.append(f"{indent}{tab}buildActionMask = 2147483647;")
    pbx.append(f"{indent}{tab}files = (")
    for f in RESOURCE_FILES:
        pbx.append(f"{indent}{tab}{tab}{build_file_refs[f]} /* {f} in Resources */,")
    pbx.append(f"{indent}{tab});")
    pbx.append(f"{indent}{tab}runOnlyForDeploymentPostprocessing = 0;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXResourcesBuildPhase section */")
    pbx.append("")

    # PBXSourcesBuildPhase
    pbx.append(f"{indent}/* Begin PBXSourcesBuildPhase section */")
    pbx.append(f"{indent}{SOURCES_UUID} /* Sources */ = {{")
    pbx.append(f"{indent}{tab}isa = PBXSourcesBuildPhase;")
    pbx.append(f"{indent}{tab}buildActionMask = 2147483647;")
    pbx.append(f"{indent}{tab}files = (")
    for f in SOURCE_FILES:
        pbx.append(f"{indent}{tab}{tab}{build_file_refs[f]} /* {f} in Sources */,")
    pbx.append(f"{indent}{tab});")
    pbx.append(f"{indent}{tab}runOnlyForDeploymentPostprocessing = 0;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End PBXSourcesBuildPhase section */")
    pbx.append("")

    # XCBuildConfiguration
    common_settings = {
        "ALWAYS_SEARCH_USER_PATHS": "NO",
        "CLANG_ENABLE_MODULES": "YES",
        "CLANG_ENABLE_OBJC_ARC": "YES",
        "CODE_SIGN_ENTITLEMENTS": "SmartWatchMac/SmartWatchMac.entitlements",
        "CODE_SIGN_STYLE": "Automatic",
        "DEVELOPMENT_TEAM": "",   # set your team ID here
        "INFOPLIST_FILE": "SmartWatchMac/Info.plist",
        "MACOSX_DEPLOYMENT_TARGET": "13.0",
        "PRODUCT_BUNDLE_IDENTIFIER": "com.prabhav.SmartWatchMac",
        "PRODUCT_NAME": "$(TARGET_NAME)",
        "SWIFT_EMIT_LOC_STRINGS": "YES",
        "SWIFT_VERSION": "5.0",
    }

    def build_settings_str(extra=None):
        s = dict(common_settings)
        if extra:
            s.update(extra)
        lines = [f"{indent}{tab}{tab}{k} = {v};" for k, v in sorted(s.items())]
        return "\n".join(lines)

    pbx.append(f"{indent}/* Begin XCBuildConfiguration section */")
    # Debug
    pbx.append(f"{indent}{BUILDCFG_DBG_UUID} /* Debug */ = {{")
    pbx.append(f"{indent}{tab}isa = XCBuildConfiguration;")
    pbx.append(f"{indent}{tab}buildSettings = {{")
    pbx.append(build_settings_str({"DEBUG_INFORMATION_FORMAT": "dwarf", "SWIFT_OPTIMIZATION_LEVEL": "-Onone"}))
    pbx.append(f"{indent}{tab}}};")
    pbx.append(f"{indent}{tab}name = Debug;")
    pbx.append(f"{indent}}};")
    # Release
    pbx.append(f"{indent}{BUILDCFG_REL_UUID} /* Release */ = {{")
    pbx.append(f"{indent}{tab}isa = XCBuildConfiguration;")
    pbx.append(f"{indent}{tab}buildSettings = {{")
    pbx.append(build_settings_str({"DEBUG_INFORMATION_FORMAT": "dwarf-with-dsym", "SWIFT_OPTIMIZATION_LEVEL": "-Owholemodule"}))
    pbx.append(f"{indent}{tab}}};")
    pbx.append(f"{indent}{tab}name = Release;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End XCBuildConfiguration section */")
    pbx.append("")

    # XCConfigurationList
    pbx.append(f"{indent}/* Begin XCConfigurationList section */")
    pbx.append(f"{indent}{CFGLIST_PRJ_UUID} /* Build configuration list for PBXProject */ = {{")
    pbx.append(f"{indent}{tab}isa = XCConfigurationList;")
    pbx.append(f"{indent}{tab}buildConfigurations = ({BUILDCFG_DBG_UUID}, {BUILDCFG_REL_UUID});")
    pbx.append(f"{indent}{tab}defaultConfigurationIsVisible = 0;")
    pbx.append(f"{indent}{tab}defaultConfigurationName = Release;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}{CFGLIST_TGT_UUID} /* Build configuration list for PBXNativeTarget */ = {{")
    pbx.append(f"{indent}{tab}isa = XCConfigurationList;")
    pbx.append(f"{indent}{tab}buildConfigurations = ({BUILDCFG_DBG_UUID}, {BUILDCFG_REL_UUID});")
    pbx.append(f"{indent}{tab}defaultConfigurationIsVisible = 0;")
    pbx.append(f"{indent}{tab}defaultConfigurationName = Release;")
    pbx.append(f"{indent}}};")
    pbx.append(f"{indent}/* End XCConfigurationList section */")

    pbx.append(f"{tab}}};")
    pbx.append(f"{tab}rootObject = {PROJECT_UUID};")
    pbx.append("}")

    pbxproj_path = os.path.join(proj_dir, "project.pbxproj")
    with open(pbxproj_path, "w") as f:
        f.write("\n".join(pbx))

    print(f"✅  Created {pbxproj_path}")
    print("   Open SmartWatchMac.xcodeproj in Xcode, set your Team in Signing,")
    print("   then build and run.")

if __name__ == "__main__":
    main()
