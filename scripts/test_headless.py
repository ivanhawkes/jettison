"""scripts/lib/headless.sh's reading of a run's validation reports."""

import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
NOISE = ("Loader Message: Removing layer VK_LAYER_MESA_overlay because it is a duplicate of VK_LAYER_MESA_overlay\n"
         "Loader Message: terminator_CreateInstance: Received return code -9 from call to vkCreateInstance in ICD "
         "/x/libvulkan_dzn.so. Skipping this driver.\n")


def issues(log):
    return subprocess.run(["bash", "-c", f'set -euo pipefail; source {HERE}/lib/headless.sh; '
                           f'headless_validation_issues "$1"', "bash", str(log)], capture_output=True, text=True)


def test_a_clean_log_has_no_issues(tmp_path):
    log = tmp_path / "run.log"
    log.write_text("frame 1\nframe 2\n")
    assert (issues(log).returncode, issues(log).stdout) == (0, "")


def test_the_loaders_noise_is_not_an_issue(tmp_path):
    log = tmp_path / "run.log"
    log.write_text(NOISE.replace("Loader Message", "[vulkan:warning] Loader Message"))
    assert (issues(log).returncode, issues(log).stdout) == (0, "")


def test_a_warning_among_noise_is_reported(tmp_path):
    log = tmp_path / "run.log"
    log.write_text("[vulkan:warning] Loader Message: Removing layer VK_LAYER_MESA_x because it is a duplicate of "
                   "VK_LAYER_MESA_y\n[vulkan:error] a real one\nValidation Error: another\n")
    result = issues(log)
    assert result.returncode == 0
    assert result.stdout == "[vulkan:error] a real one\nValidation Error: another\n"


def test_a_log_that_is_not_there_is_no_result(tmp_path):
    result = issues(tmp_path / "missing.log")
    assert result.returncode == 2 and result.stdout == ""
    assert "cannot read" in result.stderr
