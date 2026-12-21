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
    rc = env.Execute(" ".join([
        '"$PYTHONEXE"', '"$OBJCOPY"',
        "--chip", board_config.get("build.mcu", "esp32s3"),
        "merge-bin", "-o", merged_bin,
        "--flash-mode", "${__get_board_flash_mode(__env__)}",
        "--flash-freq", "${__get_board_f_image(__env__)}",
        "--flash-size", board_config.get("upload.flash_size", "8MB"),
        *flash_images,
    ]))
    if rc != 0 or not os.path.exists(merged_path):
        env.Exit(rc or 1)
    shutil.copyfile(merged_path, root_bin)
    print(f"Copied merged binary (M5Burner + M5Launcher) -> {root_bin}")

env.AddPostAction(firmware_bin, merge_bin_action)
