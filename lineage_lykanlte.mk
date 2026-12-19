#
# Copyright (C) 2026 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#

$(call inherit-product, device/samsung/lykanlte/device.mk)

# TODO: bring-up only, ADB on by default without authentication
WITH_ADB_INSECURE := true

# Inherit some common Lineage stuff.
$(call inherit-product, vendor/lineage/config/common_full_phone.mk)

# Device identifier. This must come after all inclusions.
PRODUCT_NAME := lineage_lykanlte

# Boot animation
TARGET_SCREEN_HEIGHT := 1920
TARGET_SCREEN_WIDTH := 1080
PRODUCT_DEVICE := lykanlte
PRODUCT_BRAND := samsung
PRODUCT_MODEL := SM-W2019
PRODUCT_MANUFACTURER := samsung

PRODUCT_BUILD_PROP_OVERRIDES += \
    BuildDesc="lykanltezc-user 10 QP1A.190711.020 W2019ZCU2CUK1 release-keys" \
    BuildFingerprint=samsung/lykanltezc/lykanltechn:10/QP1A.190711.020/W2019ZCU2CUK1:user/release-keys

PRODUCT_GMS_CLIENTID_BASE := android-samsung
