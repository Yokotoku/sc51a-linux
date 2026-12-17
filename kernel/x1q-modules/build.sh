#!/bin/sh
# build the out-of-tree modules against claude/work/linux-7.2.12 (kernelrelease must be 7.2.12)
set -e; D=$(cd "$(dirname "$0")" && pwd); K=$D/../../work/linux-7.2.12
[ "$(LOCALVERSION= make -s -C $K ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- kernelrelease)" = 7.2.12 ]
python3 $D/gen-npucc.py $D/../../work/ref/samsung-sm8250/drivers/clk/qcom/npucc-kona.c > $D/x1q-npucc.c.new && cmp -s $D/x1q-npucc.c.new $D/x1q-npucc.c || { [ -f $D/../../work/ref/samsung-sm8250/drivers/clk/qcom/npucc-kona.c ] && mv $D/x1q-npucc.c.new $D/x1q-npucc.c; }; rm -f $D/x1q-npucc.c.new
LOCALVERSION= make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- M=$D W=1 modules
