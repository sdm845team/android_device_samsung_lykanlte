#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: 2025 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.fixups_lib import (
    lib_fixups,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)
from extract_utils.makefiles import (
    MakefilesCtx,
)

namespace_imports = [
    'device/samsung/lykanlte',
    'hardware/qcom-caf/sm8250',
    'hardware/samsung',
    'vendor/qcom/opensource/dataservices',
    'vendor/qcom/opensource/display',
]

blob_fixups: blob_fixups_user_type = {
    'vendor/bin/pm-service': blob_fixup()
        .add_needed('libutils-v33.so'),
    'vendor/lib/hw/audio.primary.sdm845.so': blob_fixup()
        .replace_needed('libaudioroute.so', 'libaudioroute-v34.so')
        .add_needed('libshim_audioparams.so')
        .binary_regex_replace(b'str_parms_get_str', b'str_parms_get_mod'),
    'vendor/lib/hw/sound_trigger.primary.sdm845.so': blob_fixup()
        .replace_needed('libaudioroute.so', 'libaudioroute-v34.so'),
    ('vendor/lib/K12QS_libTsPdafm.so', 'vendor/lib/camera/components/com.ss.stats.pdlib.so'): blob_fixup()
        .add_needed('libshim_ion.so'),
    ('vendor/lib/libhypermotion_core.so', 'vendor/lib/libsensorlistener.so'): blob_fixup()
        .add_needed('libshim_sensorndkbridge.so'),
    'vendor/lib/libvdis_core.so': blob_fixup()
        .add_needed('libshim_ion.so')
        .add_needed('libshim_sensorndkbridge.so'),
    'vendor/lib/libhifills.so': blob_fixup()
        .add_needed('libdemangle.so')
        .add_needed('libprocessgroup.so'),
    'vendor/lib/soundfx/libswdap.so': blob_fixup()
        .remove_needed('libsecaudiocoreutils.so'),
    # libgcc helpers (__aeabi_f2lz etc.) the current bionic no longer exports.
    (
        'vendor/lib/lib_SamsungRec_06006.so',
        'vendor/lib/lib_SoundAlive_AlbumArt_ver105.so',
        'vendor/lib/lib_SoundAlive_play_plus_ver210.so',
        'vendor/lib/lib_SoundBooster_ver950.so',
    ): blob_fixup()
        .add_needed('libcompiler_rt.so'),
    ('vendor/lib64/hw/gatekeeper.mdfpp.so', 'vendor/lib64/libkeymaster2_mdfpp.so', 'vendor/lib64/libkeymaster_helper_vendor.so'): blob_fixup()
        .replace_needed('libcrypto.so', 'libcrypto-v33.so'),
    ('vendor/lib64/libwvhidl.so', 'vendor/lib64/mediadrm/libwvdrmengine.so'): blob_fixup()
        .add_needed('libcrypto_shim.so'),
    ('vendor/lib64/libsec-ril.so', 'vendor/lib64/libsec-ril-dsds.so'): blob_fixup()
        .add_needed('libcutils_shim.so'),
    'vendor/lib/hw/com.samsung.chi.override.so': blob_fixup()
        # Return every iris frame: SecCameraUsecaseFactory::ProcessCaptureResult fails every other one
        .sig_replace('01 29 13 D1 02 90', '01 29 13 E0 02 90'),
    'vendor/etc/init/vendor.samsung.hardware.camera.provider@3.0-service.rc': blob_fixup()
        .regex_replace(
            'interface vendor.samsung.hardware.camera.provider@3.0::ISehCameraProvider legacy/0',
            'interface android.hardware.camera.provider@2.4::ICameraProvider legacy/0\n'
            '    interface android.hardware.camera.provider@2.5::ICameraProvider legacy/0',
        ),
}  # fmt: skip

# Blobs shipped for one arch only, whose names also belong to source modules:
# install only the blob's arch, or the source module fills in the other one.
single_arch_packages = {
    'android.hardware.camera.provider@2.5-legacy': '32',
    'libbatterylistener': '32',
    'libcirrusspkrprot': '32',
    'libcomprcapture': '32',
    'libexthwplugin': '32',
    'libhdmiedid': '32',
    'libhfp': '32',
    'libril': '64',
    'libsndmonitor': '32',
    'libspkrprot': '32',
}


def restrict_single_arch_packages(ctx: MakefilesCtx, *args, **kwargs):
    names = ' '.join(single_arch_packages)
    out = ctx.product_mk_out
    out.write(f'\nPRODUCT_PACKAGES := $(filter-out {names},$(PRODUCT_PACKAGES))\n')
    out.write('\nPRODUCT_PACKAGES +=')
    for name, arch in single_arch_packages.items():
        out.write(f' \\\n    {name}:{arch}')
    out.write('\n')


module = ExtractUtilsModule(
    'lykanlte',
    'samsung',
    blob_fixups=blob_fixups,
    lib_fixups=lib_fixups,
    namespace_imports=namespace_imports,
    skip_main_proprietary_file=True,
)
module.add_proprietary_file('proprietary-files.txt').add_post_makefile_generation_fn(
    restrict_single_arch_packages
)

if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
