Import("env")
import os
import shutil

board_config = env.BoardConfig()
firmware_bin = "${BUILD_DIR}/${PROGNAME}.bin"
merged_bin   = "${BUILD_DIR}/${PROGNAME}_merged.bin"
root_bin     = os.path.join(env.subst("$PROJECT_DIR"), "pond.bin")

def merge_bin_action(source, target, env):
    flash_images = env.Flatten(env.get("FLASH_EXTRA_IMAGES", [])) + [
        "$ESP32_APP_OFFSET", firmware_bin
    ]
    merged_path = env.subst(merged_bin)
    env.Execute(" ".join([
        '"$PYTHONEXE"', '"$OBJCOPY"',
        "--chip", board_config.get("build.mcu", "esp32s3"),
        "merge-bin", "-o", merged_bin,
        "--flash-mode", board_config.get("build.flash_mode", "dio"),
        "--flash-freq", "${__get_board_f_flash(__env__)}",
        "--flash-size", board_config.get("upload.flash_size", "8MB"),
        *flash_images,
    ]))
    if os.path.exists(merged_path):
        shutil.copyfile(merged_path, root_bin)
        print(f"Copied M5Launcher binary -> {root_bin}")

env.AddPostAction(firmware_bin, merge_bin_action)
