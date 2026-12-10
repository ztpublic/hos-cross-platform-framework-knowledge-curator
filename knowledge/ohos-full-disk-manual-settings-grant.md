---
{
  "schema_version": 1,
  "id": "ohos-full-disk-manual-settings-grant",
  "title": "Guide users to system settings for ACCESS_USER_FULL_DISK",
  "topic_key": "permissions.ohos-full-disk-manual-settings-grant",
  "area": "permissions",
  "scope": "common",
  "frameworks": [],
  "summary": "Check ohos.permission.ACCESS_USER_FULL_DISK with checkAccessTokenSync and open the app's system settings page when ungranted, because its grantMode is MANUAL_SETTINGS and requestPermissionsFromUser rejects without prompting.",
  "when_to_use": "Calling requestPermissionsFromUser for ohos.permission.ACCESS_USER_FULL_DISK shows no system dialog and fails immediately (errorReason 6), even when the permission is declared in module.json5 and allowed by the profile ACL.",
  "applicability": "OH PC/2in1 and tablet developer/file-management applications approved for the restricted system_basic ACCESS_USER_FULL_DISK ACL. Ordinary document apps that do not qualify for full-disk ACL should keep DocumentViewPicker plus persistPermission/activatePermission.",
  "keywords": [
    "ACCESS_USER_FULL_DISK",
    "MANUAL_SETTINGS",
    "requestPermissionsFromUser",
    "errorReason 6",
    "checkAccessTokenSync",
    "application_info_entry",
    "com.huawei.hmos.settings",
    "full disk permission",
    "ACL"
  ],
  "related": [
    "document-picker-uri-access",
    "qt-ohos-work-folder-grant"
  ],
  "status": "scoped",
  "evidence_tier": "source-reviewed",
  "pc_validation": "not-run"
}
---

# Guide users to system settings for ACCESS_USER_FULL_DISK

## When to use

Calling requestPermissionsFromUser for ohos.permission.ACCESS_USER_FULL_DISK shows no system dialog and fails immediately (errorReason 6), even when the permission is declared in module.json5 and allowed by the profile ACL.

## Recommended approach

Check ohos.permission.ACCESS_USER_FULL_DISK with checkAccessTokenSync and open the app's system settings page when ungranted, because its grantMode is MANUAL_SETTINGS and requestPermissionsFromUser rejects without prompting.

## Implementation steps

1. Declare ohos.permission.ACCESS_USER_FULL_DISK with localized reason strings in module.json5 and ensure the signing profile's allowed-acls approves it.
2. Obtain the application's accessTokenId and bundleName via bundleManager.getBundleInfoForSelf(GET_BUNDLE_INFO_WITH_APPLICATION).
3. Check grant state synchronously with abilityAccessCtrl.createAtManager().checkAccessTokenSync(tokenId, 'ohos.permission.ACCESS_USER_FULL_DISK').
4. If not PERMISSION_GRANTED, show an in-app prompt explaining why full-disk access is required instead of calling requestPermissionsFromUser.
5. When the user confirms, launch system settings directly to the app's details page with Want { bundleName: 'com.huawei.hmos.settings', abilityName: 'com.huawei.hmos.settings.MainAbility', uri: 'application_info_entry', parameters: { pushParams: bundleName } } and re-check the token on foreground return.

## Conditions and alternatives

ACCESS_USER_FULL_DISK is a restricted system_basic permission requiring store/profile ACL review; apps without full-disk scenarios are rejected during store review and should use picker grants or specific Documents/Download/Desktop directory permissions instead. Re-check on resume because the user toggles the switch outside the app.

## Common mistakes

Calling requestPermissionsFromUser and treating errorReason 6 as a missing manifest entry. Assuming an approved ACL in the profile automatically grants the permission without user action in Settings. Redirecting to Settings before showing an explanatory dialog.

## Check it works

Install on a device with the ACL profile, confirm checkAccessTokenSync starts ungranted, verify the prompt opens the exact app-details page in Settings, toggle full-disk access on, return to the app, and confirm directory reads/writes under shared user storage (the currentUser directory) succeed.
