#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds these modules against a configured, built TECHO5 athena kernel tree (see ../README.md).
#
#   kernel/modules/build.sh KTREE OUT      (CROSS_COMPILE, JOBS)
#
# The tree must be the one the running kernel came from: several modules copy private structures
# out of it. OUT gets the .ko files, the SCP's included.
set -euo pipefail
[ $# -eq 2 ] || { sed -n '3,9p' "$0" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
KTREE=$(cd "$1" && pwd)
mkdir -p "$2"
OUT=$(cd "$2" && pwd)
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mk() { make -s -j"${JOBS:-4}" -C "$KTREE" "$@"; }

# 1. The SCP co-processor's own drivers, from the tree (CONFIG_MTK_SCP=m, CONFIG_RPMSG_MTK_SCP=m).
mk drivers/remoteproc/mtk_scp.ko drivers/remoteproc/mtk_scp_ipi.ko drivers/rpmsg/mtk_rpmsg.ko
cp "$KTREE"/drivers/remoteproc/mtk_scp.ko "$KTREE"/drivers/remoteproc/mtk_scp_ipi.ko \
	"$KTREE"/drivers/rpmsg/mtk_rpmsg.ko "$OUT/"

# 2. The camera sensor with its 1024x768 and 1920x1080 modes.
mkdir "$T/ov"
python3 "$HERE/ov13855_lab/modes.py" "$HERE/../camera" "$T/ov"
mk M="$T/ov" modules
cp "$T/ov/ov13855_lab.ko" "$OUT/"

# 3. The ISP: copies of the tree's MDP3 driver and CMDQ helper, changed here, with dip_lab.
D=$T/mdp
mkdir "$D"
cp "$KTREE"/drivers/media/platform/mediatek/mdp3/*.[ch] "$KTREE"/drivers/soc/mediatek/mtk-cmdq-helper.c \
	"$KTREE"/drivers/media/platform/mediatek/mdp3/Makefile "$D/"
cp "$HERE"/dip/*.c "$HERE"/dip/*.h "$HERE"/dip/*.inc "$D/"
{
	echo "obj-m += mtk-cmdq-helper.o dip_lab.o dip_status.o"
	echo "dip_lab-y := dip_probe.o dip_bind.o"
	echo "ccflags-y += -DCONFIG_MTK_CMDQ_MODULE=1 -DCONFIG_VIDEO_MEDIATEK_MDP3_MODULE=1"
} >> "$D/Makefile"
# This kernel's private types and register offsets: checked, not assumed.
grep -q "DISP_REG_MUTEX_EN(n).*(0x20 + 0x20 " "$KTREE/drivers/soc/mediatek/mtk-mutex.c"
sed -n "/^struct mtk_mutex {/,/^};/p" "$KTREE/drivers/soc/mediatek/mtk-mutex.c" > "$D/mutex-layout.h"
grep -q "mtk_mutex_enable_by_cmdq(mutex" "$D/mtk-mdp3-cmdq.c"
sed -i "/^static struct mtk_mutex \*__get_mutex/i #include \"mutex-layout.h\"
/mtk_mutex_enable_by_cmdq(mutex/ {
  r $HERE/dip/mutex.inc
  d
}" "$D/mtk-mdp3-cmdq.c"
# v4l2_device_unregister alone leaves the m2m node registered.
sed -i -f "$HERE/dip/lifecycle.sed" "$D/mtk-mdp3-core.c"
sed -i "s/devm_kfree(mdp->comp\[i\]->comp_dev, mdp->comp\[i\])/devm_kfree(\&mdp->pdev->dev, mdp->comp[i])/" "$D/mtk-mdp3-comp.c"
sed -i -f "$HERE/dip/response.sed" "$D/mdp_sm_mt8183.h"
sed -i -f "$HERE/dip/kukui.sed" "$D/mtk-img-ipi.h"
sed -i "/task.config = ctx->mdp_dev->vpu.config;/r $HERE/dip/verify.inc" "$D/mtk-mdp3-m2m.c"
sed -n "/^struct cmdq_thread {/,/^};/p; /^#define CMDQ_THR_\(CURR_ADDR\|WAIT_TOKEN\|CURR_STATUS\|IRQ_STATUS\)\>/p" \
	"$KTREE/drivers/mailbox/mtk-cmdq-mailbox.c" > "$D/thread-layout.h"
cat "$HERE/dip/direct.inc" >> "$D/mtk-mdp3-cmdq.c"
sed "s#@DIP@#$HERE/dip#" "$HERE/dip/watch.sed" > "$T/watch.sed"
sed -i -f "$T/watch.sed" "$D/mtk-mdp3-cmdq.c"
grep -q "One pipe only" "$D/mtk-mdp3-cmdq.c"
sed -i "1i static bool dispatch;\nmodule_param(dispatch, bool, 0400);" "$D/mtk-mdp3-m2m.c"
sed -i "1i #include <linux/module.h>" "$D/mtk-mdp3-m2m.c"
# Mark the modified copies while retaining upstream headers.
for file in mtk-mdp3-{cmdq,core,comp,m2m}.c mdp_sm_mt8183.h mtk-img-ipi.h; do
	sed -i '1{
/SPDX-License-Identifier/a /* Modified by d1scolor between 2026-12-15 and 2026-12-31 for the Athena ISP module. */
/SPDX-License-Identifier/!i /* Modified by d1scolor between 2026-12-15 and 2026-12-31 for the Athena ISP module. */
}' "$D/$file"
done
echo '# Modified by d1scolor between 2026-12-15 and 2026-12-31 for the Athena ISP module.' >> "$D/Makefile"
mk M="$D" CONFIG_VIDEO_MEDIATEK_MDP3=m modules
cp "$D"/*.ko "$OUT/"

# 4. The video codecs: one source, two modules.
mkdir "$T/vc"
cp "$HERE/vcodec/vdec_compat.c" "$T/vc/"
printf '#define VENC_COMPAT 1\n#include "vdec_compat.c"\n' > "$T/vc/venc_lab.c"
echo "obj-m := venc_lab.o vdec_compat.o" > "$T/vc/Makefile"
mk M="$T/vc" W=1 modules
cp "$T/vc/vdec_compat.ko" "$T/vc/venc_lab.ko" "$OUT/"

# 5. The VPU.
cp -r "$HERE/vpu" "$T/vpu"
mk M="$T/vpu" modules
cp "$T/vpu/vpu_catalog.ko" "$OUT/"

for m in "$OUT"/*.ko; do "${CROSS_COMPILE}strip" --strip-debug "$m"; done
echo "modules for $(make -s -C "$KTREE" kernelrelease):"
(cd "$OUT" && ls -- *.ko)
