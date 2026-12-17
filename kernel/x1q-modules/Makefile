# SC-51A out-of-tree modules (Claude, 2026-12-05, docs/accel-bringup.md). Build against the kernel work tree:
#   make -C ../../work/linux-7.2.12 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- LOCALVERSION= M=$PWD modules
# (or kernel/x1q-modules/build.sh). x1q-npucc reuses clk-qcom's internal headers; the symbols it needs are exported.
obj-m += x1q-npucc.o x1q-npu.o x1q-ion.o x1q-cvp.o x1q-pas-probe.o
ccflags-y += -I$(srctree)/drivers/clk/qcom
