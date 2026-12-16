# DFGT protocol sources

The protocol implementation is based on independently published interoperability
information and is validated against the connected hardware before use.

Primary references:

- Linux `hid-lg4ff`:
  <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-lg4ff.c>
- `new-lg4ff`:
  <https://github.com/berarma/new-lg4ff/blob/master/hid-lg4ff.c>
- Microsoft DirectInput `DICONDITION` semantics:
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416601(v=vs.85)>

Known DFGT facts used by the implementation:

- Native USB identity: `VID_046D&PID_C29A`.
- HID output report: report ID `0x00` plus a seven-byte payload.
- Range command: `F8 81 <degrees-low> <degrees-high> 00 00 00`.
- Stop all: `F3 00 00 00 00 00 00`.
- Stop slot one: `13 00 00 00 00 00 00`.
- Constant force in slot one: `11 08 <level> 80 00 00 00`.
- Spring, damper and friction use the wheel's native condition-effect slots.
- DirectInput condition coefficients are signed: negative coefficients produce
  restoring/resisting force for spring, damper and friction effects.

No Logitech binaries, SDK files, firmware or private signing material are
redistributed by this project.


## Native-mode preparation

The original Windows agent currently looks for the native product ID only.
Compatibility identities C294 and C298 are shared by multiple wheel models.
The USB device revision must be considered before selecting a mode-switch
command. The public Linux wheel-identification data describes the DFGT 13xx
revision family and a known overlapping G29 1350–1357 revision range.

References:
- Linux wheel identification and mode-switch protocol:
  <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-lg4ff.c>
- Windows USB revision in hardware IDs:
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/install/standard-usb-identifiers>

The independent C++ header DfgtNativeMode.h classifies these identities and
serializes the two eight-byte reports (including report ID zero) for offline
testing. A compatibility candidate is not proof of physical model identity.
Native PID is a current USB identity, not proof of the underlying model.

No live HID writes, automatic mode transition, agent behavior change or
driver removal is included. Before enabling transport, verify the revision
and HID report length on real hardware, reject ambiguous/multiple targets,
test bounded writes and re-enumeration in an isolated Windows environment,
and confirm that only a native DFGT is passed to the force-feedback broker.
Disconnect motor power for initial USB-only identity experiments, if the
wheel enumerates without it. Do not send torque commands during discovery.
