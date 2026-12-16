# Verification regression matrix

Use a disposable Windows test environment or a physical test machine with a verified rollback plan. Do not disable Secure Boot or HVCI to simulate a failure on a working machine. Prefer mocked results for negative tests.

| Scenario | Expected verification result |
| --- | --- |
| Secure Boot false or unavailable | passed=false |
| HVCI configured but not running | passed=false |
| VBS not running | passed=false |
| Wheel disconnected, stale PnP records remain | passed=false |
| Only USB or only HID node present | passed=false |
| Present node missing a matching signed-driver record | passed=false |
| Legacy Logitech OEM driver bound to a present DFGT node | passed=false |
| Legacy service running | passed=false |
| Missing OEM CLSID registry value | passed=false |
| Missing install manifest or zero manifest files | passed=false |
| Manifest file hash mismatch | passed=false |
| Both healthy DFGT nodes bound to signed Microsoft input.inf, HVCI and Secure Boot active, manifest and provider checks pass, no running legacy services | passed=true |

The hardware-independent regression suite in `ffb-driver/tests/VerifyHvciStack.Tests.ps1` exercises these cases using mocked system queries and temporary files. It runs in the release build unless `-SkipTests` is used. Physical validation is still required; test results must be recorded from a successful run. Verification is read-only. A passing result is not proof of game compatibility, safe motor behavior or complete removal of all legacy driver packages. Check these independently before release.
