Copyright (C) 2026 The LineageOS Project

Device tree for Samsung Galaxy W2019 (lykanlte)
==============

Samsung's SDM845 clamshell with an inner and an outer display, a keypad and
outer touch keys. Built with the 4.19 kernel in `kernel/samsung/sdm845`.

Working:
- Both displays with the lid switch, AOD on the outer display, mDNIe
- Calls, SMS and data; IMS (VoLTE and Wi-Fi calling) through PhhIms
- Wi-Fi (including WPA3-Personal), Bluetooth, NFC
- Cameras, including the telephoto one
- Side fingerprint sensor and iris unlock
- Audio: speaker, earpiece, both microphones, Bluetooth audio, Dolby
- Keypad and touch key backlights, sensors, charging, thermal HAL

Known gaps:
- No DisplayPort: the USB-C SBU lines go to the headset path
- No Google hotword: there is no keyphrase enrollment app
- The USB-C analog headset and GPS are untested
- No skin temperature throttling: thermal-engine has no config
