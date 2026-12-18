# Alpha 4 setup preview

Development only. Keep the verified Alpha 3 ZIP and runtime hashes, the
independent Alpha 2 package and user profiles. Live installation remains untested. No upgrade of the reference PC is implied.

## Package and trust

The optional Build-Release switch `-BuildSetup` publishes a separate
framework-dependent x64 WPF setup executable and SHA-256 sidecar under
the versioned setup directory. The regular ZIP excludes setup and lab
tools. CI builds the preview without publishing it as a release.
The setup self-check verifies its embedded runtime and maintenance scripts
against the release manifest. Check the entire executable against a
separately trusted checksum before use. A matching embedded manifest
alone cannot establish authorship.

Requirements include Windows 11 x64, .NET 10 Desktop Runtime and a
permitted PowerShell host. Setup uses machine-wide PowerShell 7 or
Windows PowerShell under System32. It does not relax execution policy.
If scripts are blocked, stop and retain the existing installation.
The worker has not been validated on this machine. Do not select an
alternative shell from a writable user folder for elevated execution.

## Maintenance flow

1. Close games, profile editor, agent and broker. Disconnect USB and
   motor power. Use the same Windows account throughout. Never approve
   a different account in UAC.
2. Check both versions. Older manifests have no version field, so
   verify that installation using the saved release hashes before
   selecting upgrade. Setup accepts increasing numeric versions, numbered
   previews of the same channel and preview-to-final transitions.
3. Review the selected action. Only continue with explicit permission.
   The elevated process rechecks identity, bundle and action, stages
   fixed files under Program Files and invokes the existing ownership
   and registration scripts. It does not launch a motor test or agent.
   The existing installer registers the tray agent for future logon.
4. Verify the five runtime hashes, both COM registrations, autostart and
   profile availability before considering a separate device check.

Repair refreshes a verified installation. Removal uses the existing
ownership rules. Both refuse modified or extra files. User profiles
remain under LocalAppData.


## Failure handling

Keep existing backups and migration evidence. Setup does not create version snapshots or offer version rollback. On failure keep the wheel disconnected and preserve logs and registration exports. Do not bypass ownership checks. Windows Installed Apps integration is still pending.
