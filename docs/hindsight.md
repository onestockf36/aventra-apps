# Hindsight

Your car's backup camera, one tap away on iDrive 6.

Hindsight adds a page under **My Vehicle** that asks the car to show its own reversing camera without selecting
reverse. It is for NBT Evo iDrive 6 cars with a factory camera and a camera icon on the parking sensor screen.

**Hindsight has not opened a camera on a real car yet.** Version 0.2.1 installed and ran on one, but a bug kept it from
connecting to the car network. Version 0.2.2 fixes that. Whether the car accepts the repeated request away from the
parking screen is still unknown. Try it parked first.

[Download the installer for Windows or macOS](https://github.com/onestockf36/aventra-apps/releases)

Hindsight is one of the [Aventra Apps](https://github.com/onestockf36/aventra-apps), an independent project. It is not
affiliated with or endorsed by BMW, iDriveDeck or any other iDrive app project. It includes open-source code from
iDriveDeck, used under the [MIT License](https://github.com/onestockf36/aventra-apps/blob/main/LICENSE).

It was called CamDeck in version 0.1.0. Installing Hindsight replaces that version and keeps its saved camera request.
The files on the head unit are still named CamDeck.

## Use

1. Park, keep the ignition on, and open **My Vehicle > Hindsight**.
2. Press **Setup**. Within about 20 seconds, open the parking sensor screen with the parking button and tap its
   camera icon. Make that the last thing you tap: Setup keeps the last request it hears, and buttons for other
   parking functions can use the same request.
3. Stay on the camera picture until 1 minute after pressing Setup. Leaving early records the request to leave.
4. Return to Hindsight. It should show `Camera request saved. Try Open camera.`
5. Press **Open camera**. Setup is needed only once.

Hindsight does not change the car's speed limits for the camera. Do not rely on it in place of selecting reverse.

## Messages

| Message | Meaning |
| --- | --- |
| Camera request saved. Try Open camera. | Setup recorded what the camera icon sends. |
| Could not connect to the car network. | With no number after it, this is version 0.2.1 or older, which cannot connect. Install the latest version and restart iDrive. |
| Could not connect to the car network (1), (2) or (3). | 1: iDrive's network service did not answer. 2: it answered but did not accept Hindsight. 3: it closed the connection. Restart iDrive and try again. |
| No camera request seen. Log saved. | iDrive's messages were visible, but none was a known camera request. Run Setup again and open the camera while it listens. |
| Setup heard nothing. Log saved. | Hindsight connected, but iDrive passed on no messages at all. |
| Lost the car network. Run Setup again. | The connection dropped during Setup, so nothing was saved. |
| Camera request sent. | The request was sent and the car reported no error. The camera may still not appear. |
| The car refused the camera request. | The car answered with an error. |
| Camera control is not available now. | The parking or camera module is not on the network. Check the ignition. |

After a failed attempt, keep `CamDeck.log` (the last Setup) and `CamDeck-open.log` (the last **Open camera**) from
`/var/opt/hmi/data/ID5`. They list the messages seen. Message contents are recorded only for camera and parking view functions, not for other systems.

## How it works

iDrive talks to the parking and camera modules over MOST. Setup listens, without sending commands, for up to 45
seconds and stores the last request for each known camera function in `/var/opt/hmi/data/ID5/CamDeck.request`.
**Open camera** sends that stored request again.

Only these requests can be stored or sent. The numbers depend on the firmware, so each has two. The stored file is
checked against the same list every time it is read.

| Request | Module | Function |
| --- | --- | --- |
| Parking functions request | `C0.03` | `C05` or `C23` |
| Rear view control | `E2.02` | `674` or `6A0` |
| Top view control | `E2.05` | `6A0` or `C18` |
| Side view control | `E2.06` | `690` or `C18` |

The values inside the parking functions request are not documented. Some may select other parking functions, such as
the parking assistant, and Hindsight cannot tell them apart. This is why the camera icon must be the last thing tapped
during Setup, and why the first **Open camera** must be done while parked. If anything other than the camera appears,
cancel it and run Setup again.

## Install and remove

You need a Windows or macOS computer and an ENET cable or Wi-Fi adapter for the car's diagnostic port.

1. Park, wake iDrive, connect the adapter, and enable temporary SSH with the
   [Bavarian SSH Client](https://ssh.bavarian-aa.uk/).
2. Unzip the download and open **Hindsight Installer** from the folder for your computer: `windows-x64` for most Windows
   PCs, `windows-arm64`, `mac-apple-silicon` or `mac-intel`. It opens a page in your browser.
3. Choose **Check compatibility** and confirm the head unit's SSH fingerprint, then choose **Install Hindsight**.
4. Write down the backup folder it shows. Restart iDrive while parked.

The downloads are not signed, so Windows or macOS may warn before opening them. On a Mac, allow the program under
**System Settings > Privacy & Security**.

Other installed menus stay as they are. Installing again updates Hindsight and moves the previous version to a backup
folder. If a step fails, the installer puts the previous version back. To remove Hindsight, choose **Remove Hindsight**
under **Operation** and restart iDrive while parked.
