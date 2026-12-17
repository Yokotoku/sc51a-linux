# sc51a-linux — the Galaxy S20 5G (docomo SC-51A) as a small Linux server

UEFI (Mu-Silicium) started by the Samsung bootloader boots mainline Linux 7.2.12 + patches and Debian trixie natively, without
Android. Headless, powered over USB-C. The full documentation is in Japanese ([README.md](README.md)).

- **Only for the SC-51A (x1q, Snapdragon 865).** Do not use it on any other S20 model.
- Needs an unlocked bootloader. **All data on the phone is lost.** Knox is tripped for good.
- The scripts drive the charger and PMIC directly; a mistake can damage the battery. Tested on **one** phone. No warranty.
- Works: UFS, microSD, USB 3, USB Ethernet / Wi-Fi adapters, cpufreq, charge control, reboot, power-off on power loss.
- Experimental: GPU (Vulkan compute), video codec, DSP, NPU (kernel side only).
- Not tested or not supported: display and touch, internal Wi-Fi/Bluetooth, modem, GPS, sensors, cameras, audio, suspend,
  other firmware versions, runs beyond 3 days or long runs under load (about 63 hours mostly idle was fine).
- Known problem: one unexplained hang during a reboot test (before the initramfs). Returning to stock Android after installing
  Debian, and a full restore, have not been tested end to end.
- No Samsung/Qualcomm firmware is included. Do not redistribute built images: they contain proprietary UEFI drivers, the stock
  device tree and your SSH public key.
