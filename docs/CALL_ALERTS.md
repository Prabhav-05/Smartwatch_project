# Calls, reminders and inactivity

The Android companion needs **Contacts** permission to look up the caller's saved
name and **Phone** permission to observe cellular calls being answered or ended.
Open the updated companion to grant these. Both are optional for the rest of the
watch features; the app falls back to notification metadata if unavailable.

Contact lookup uses a contact URI or phone number supplied by the call
notification. It prefers the saved Contacts display name over caller-ID metadata.
If an app withholds both the number and contact URI, or the number is hidden,
there is no reliable way to recover the saved contact name from the notification.
The app does not request call-log access.

An explicit incoming-to-ongoing CallStyle update triggers immediate reconciliation
of the complete active-notification snapshot. Answers within five seconds and
replacement notification keys have no minimum ringing delay. A different incoming
call wins over an ongoing call from the same dialer, so call waiting is not ended
by package name alone. Where Android supplies subscription IDs, cellular stop
signals are matched to that subscription; ambiguous aggregate signals are treated
conservatively while another subscription is ringing.

Removed notifications and older dialer updates are reconciled after 600 ms to
allow notification-key replacement. An incomplete repost of the same key retains
the ringing state until an explicit answer or removal. Listener connection,
watch connection and app/permission changes reconcile the current snapshot;
phone-state registration also captures its initial state. DND and the active call
identity are checked again when a contact lookup completes and before a queued
call update is sent. Ending a call cancels its lookup, so late results cannot
restart the alert. On the watch, call end cancels the call's flash and vibration;
other active alerts retain their own ownership.

Ordinary notifications carry a source key and content revision. Removing or
replacing the source cancels old burst/held work. Delivery after burst settling
or Bluetooth reconnection rechecks the revision, app allowance and current DND
window. Identical reposts retain their revision, so duplicate suppression does
not invalidate a still-pending notification.

**Time to move** shows a countdown and dismisses after exactly **45 seconds**.
Timer-completion alerts retain their existing 60-second limit.

**Smart and Always AOD** turn the panel off after **10 minutes of physical
stillness**. This is separate from display wake and button activity. The movement
detector compares acceleration vectors (including orientation changes), rejects
isolated spikes and small sensor noise, and schedules the AOD cutoff directly.
A notification can temporarily wake the screen without restarting the ten-minute
stillness period. Smart mode also respects the night/DND window.

Regression checks cover contact-name priority, number validation, call waiting,
key replacement, subscription matching, notification revision cancellation,
physical stillness/noise/tilt, 45-second dismissal, flash cancellation and the
ten-minute boundary for both AOD modes. Real cellular/VoIP calls and call waiting
are still needed to validate the specific phone/dialer's notification behavior.

API references: [CallStyle](https://developer.android.com/reference/android/app/Notification.CallStyle),
[phone state broadcasts](https://developer.android.com/reference/android/telephony/TelephonyManager#ACTION_PHONE_STATE_CHANGED),
[contact lookup](https://developer.android.com/reference/android/provider/ContactsContract.PhoneLookup).
