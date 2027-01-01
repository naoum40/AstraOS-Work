# AstraOS Plymouth Theme (`astraos-logo`)

The AstraOS boot splash: the official "AstraOS" boot logo
(`astraos-boot.png`, background `#1e1e1e`) centred on a matching flat
background, with a real boot progress bar (indigo `#818cf8`) driven by
Plymouth's boot progress. A password dialog is shown for encrypted disks.

Derived from the Cutefish `cutefish-logo` script (GPL-2.0+, original
script by Charlie Brej). The upstream Cutefish themes in this repository
are left untouched; this theme is additive. The password-dialog assets
(`entry*.png`, `bullet*.png`) are duplicated from the upstream Cutefish
theme so the encrypted-disk prompt works out of the box.

## Install (on a running AstraOS system)

    sudo cp -r plymouth-theme/astraos-logo /usr/share/plymouth/themes/
    sudo plymouth-set-default-theme astraos-logo
    sudo update-initramfs -u

Part of AstraOS ISO 1 (boot branding).
