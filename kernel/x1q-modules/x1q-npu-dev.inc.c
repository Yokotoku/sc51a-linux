// SPDX-License-Identifier: GPL-2.0-only
/*
 * x1q-npu stage 2: /dev/msm_npu (included by x1q-npu.c). Claude, 2026-12-05.
 * ioctl ABI and IPC packets: Samsung SM8250 kernel include/uapi/linux/msm_npu.h, drivers/media/platform/msm/npu
 * (npu_host_ipc.h, npu_mgr.c, npu_dev.c). Behaviour as there, simplified: one firmware session for all clients,
 * no SSR, no DCVS (fixed power level), FW properties and caps forwarded to the firmware.
 */
#define MSM_NPU_IOCTL_MAGIC		'n'
struct msm_npu_get_info_ioctl { u32 firmware_version; u32 flags; };
struct msm_npu_map_buf_ioctl { s32 buf_ion_hdl; u32 size; u64 npu_phys_addr; };
struct msm_npu_unmap_buf_ioctl { s32 buf_ion_hdl; u64 npu_phys_addr; };
struct msm_npu_load_network_ioctl_v2 {
	u64 buf_phys_addr, patch_info; s32 buf_ion_hdl; u32 buf_size, first_block_size, flags, network_hdl,
	priority, perf_mode, num_layers, patch_info_num, reserved;
};
struct msm_npu_unload_network_ioctl { u32 network_hdl; };
struct msm_npu_exec_network_ioctl_v2 { u64 stats_buf_addr, patch_buf_info; u32 network_hdl, async, flags, stats_buf_size, patch_buf_info_num, reserved; };
struct msm_npu_patch_info_v2 { u32 value, chunk_id, instruction_size_in_bytes, variable_size_in_bits, shift_value_in_bits, loc_offset; };
struct msm_npu_patch_buf_info { u64 buf_phys_addr; u32 buf_id; };
struct msm_npu_event {
	u32 type;
	union { struct { u32 network_hdl; s32 exec_result; u32 stats_buf_size; } exec_v2_done; u8 data[128]; } u;
	u32 reserved[4];
};
struct msm_npu_property { u32 prop_id, num_of_params, network_hdl; u32 prop_param[8]; };
#define MSM_NPU_GET_INFO	_IOWR(MSM_NPU_IOCTL_MAGIC, 1, struct msm_npu_get_info_ioctl)
#define MSM_NPU_MAP_BUF		_IOWR(MSM_NPU_IOCTL_MAGIC, 2, struct msm_npu_map_buf_ioctl)
#define MSM_NPU_UNMAP_BUF	_IOWR(MSM_NPU_IOCTL_MAGIC, 3, struct msm_npu_unmap_buf_ioctl)
#define MSM_NPU_UNLOAD_NETWORK	_IOWR(MSM_NPU_IOCTL_MAGIC, 5, struct msm_npu_unload_network_ioctl)
#define MSM_NPU_LOAD_NETWORK_V2	_IOWR(MSM_NPU_IOCTL_MAGIC, 7, struct msm_npu_load_network_ioctl_v2)
#define MSM_NPU_EXEC_NETWORK_V2	_IOWR(MSM_NPU_IOCTL_MAGIC, 8, struct msm_npu_exec_network_ioctl_v2)
#define MSM_NPU_RECEIVE_EVENT	_IOR(MSM_NPU_IOCTL_MAGIC, 9, struct msm_npu_event)
#define MSM_NPU_SET_PROP	_IOW(MSM_NPU_IOCTL_MAGIC, 10, struct msm_npu_property)
#define MSM_NPU_GET_PROP	_IOW(MSM_NPU_IOCTL_MAGIC, 11, struct msm_npu_property)
#define MSM_NPU_EVENT_TYPE_EXEC_V2_DONE	0x10000002
#define MSM_NPU_FEATURE_MULTI_EXECUTE	0x1
#define MSM_NPU_FEATURE_ASYNC_EXECUTE	0x2
#define PROP_ID_FW_STATE	0x100
#define PROP_ID_PERF_MODE	0x101
#define PROP_ID_PERF_MODE_MAX	0x102
#define PROP_ID_DRV_VERSION	0x103
#define PROP_ID_HARDWARE_VERSION 0x104
#define PROP_ID_IPC_QUEUE_INFO	0x105
#define PROP_ID_DRV_FEATURE	0x106
#define FIRMWARE_VERSION	0x00001000	/* what msm_npu reports in GET_INFO */
#define NPU_HW_VERSION_REG	0x0
#define NPU_IPC_CMD_UNLOAD	0x02
#define NPU_IPC_CMD_LOAD_V2	0x09
#define NPU_IPC_CMD_EXECUTE_V2	0x0a
#define NPU_IPC_CMD_SET_PROPERTY 0x0c
#define NPU_IPC_CMD_GET_PROPERTY 0x0d
#define NPU_IPC_MSG_LOAD_DONE	0x10001
#define NPU_IPC_MSG_UNLOAD_DONE	0x10002
#define NPU_IPC_MSG_EXECUTE_V2_DONE 0x10006
#define NPU_IPC_MSG_NOTIFY_PWR_DONE 0x10007
#define NPU_IPC_MSG_SET_PROPERTY_DONE 0x10008
#define NPU_IPC_MSG_GET_PROPERTY_DONE 0x10009
#define NPU_IPC_MSG_GENERAL_NOTIFY 0x10010
#define MAX_NETWORKS		32
#define MAX_PATCH		160	/* NPU_MAX_PATCH_NUM */
#define MAX_STATS		16384	/* NPU_MAX_STATS_BUF_SIZE */
#define CMD_TIMEOUT		(20 * HZ)

struct npu_client;
struct npu_cmd {			/* a command waiting for its answer from the firmware */
	struct list_head list; u32 trans_id, type; struct completion done; bool answered, consumed; ktime_t t0;
	s32 status; u32 net_hdl; u32 *data; u32 data_len;	/* answer payload (stats, property params) */
	bool async; struct npu_client *client; u32 user_net_hdl; u64 stats_user; u32 stats_user_size;
};
struct npu_net { bool used; u32 id, hdl, num_layers; u64 phys; struct npu_client *client; bool async; };
struct npu_buf { struct list_head list; s32 fd; struct dma_buf *db; struct dma_buf_attachment *at; struct sg_table *sgt; dma_addr_t iova; size_t size; };
struct npu_kevent { struct list_head list; struct msm_npu_event ev; u32 *stats; u32 stats_len; u64 stats_user; };
struct npu_client { struct x1q_npu *n; struct mutex lock; struct list_head bufs, events; wait_queue_head_t wait; };
struct npu_stage2 {
	struct miscdevice misc; struct x1q_npu *n;
	spinlock_t cmd_lock; struct list_head cmds;
	struct mutex ipc_lock;			/* TCM queue accesses */
	struct work_struct rx_work; struct delayed_work poll_work;
	struct npu_net nets[MAX_NETWORKS]; int clients;
};

static bool trace_ioctl;
module_param(trace_ioctl, bool, 0644);
MODULE_PARM_DESC(trace_ioctl, "log /dev/msm_npu property requests and execute latencies (bring-up)");

static void npu2_kick(struct x1q_npu *n) { if (n->s2) queue_work(system_highpri_wq, &n->s2->rx_work); }

static int npu2_send(struct x1q_npu *n, int q, void *pkt)
{
	int ret, tries = 5;
	mutex_lock(&n->s2->ipc_lock);
	while ((ret = ipc_write(n, q, pkt)) == -ENOSPC && --tries) { mutex_unlock(&n->s2->ipc_lock); msleep(20); mutex_lock(&n->s2->ipc_lock); }
	mutex_unlock(&n->s2->ipc_lock);
	if (!ret) mod_delayed_work(system_highpri_wq, &n->s2->poll_work, msecs_to_jiffies(20));
	return ret;
}

static struct npu_cmd *cmd_new(struct x1q_npu *n, u32 type)
{
	struct npu_cmd *c = kzalloc(sizeof(*c), GFP_KERNEL); unsigned long fl;
	if (!c) return NULL;
	init_completion(&c->done); c->type = type;
	spin_lock_irqsave(&n->s2->cmd_lock, fl); c->trans_id = ++n->trans_id; list_add_tail(&c->list, &n->s2->cmds);
	spin_unlock_irqrestore(&n->s2->cmd_lock, fl);
	return c;
}
static void cmd_free(struct x1q_npu *n, struct npu_cmd *c)
{
	unsigned long fl; bool taken;
	spin_lock_irqsave(&n->s2->cmd_lock, fl);
	taken = list_empty(&c->list);			/* the rx work already took it off the list */
	if (!taken) list_del_init(&c->list);
	spin_unlock_irqrestore(&n->s2->cmd_lock, fl);
	/* after a timeout the answer may be in flight: the rx work fills and completes the command right after
	 * taking it, so wait for that before freeing (no use-after-free) */
	/* (only if cmd_wait did not already consume the completion: waiting again cost 1 s per command, 2026-12-05) */
	if (taken && !c->consumed && !wait_for_completion_timeout(&c->done, HZ))
		dev_warn(n->dev, "command %u: late answer still pending\n", c->trans_id);
	kfree(c->data); kfree(c);
}
static int cmd_wait(struct x1q_npu *n, struct npu_cmd *c, const char *what)
{
	long t = wait_for_completion_interruptible_timeout(&c->done, CMD_TIMEOUT);
	if (t > 0) { c->consumed = true; return c->status ? -EIO : 0; }
	dev_err(n->dev, "%s: %s (FW_CTRL_STATUS %08x)\n", what, t ? "interrupted" : "timeout", rd(n, NPU_GPR0));
	return t ? (int)t : -ETIMEDOUT;
}

/* answers from the firmware: APPS response queue (work, from the IPC irq and a 20 ms poll while commands wait) */
static void npu2_rx(struct work_struct *w)
{
	struct npu_stage2 *s2 = container_of(w, struct npu_stage2, rx_work); struct x1q_npu *n = s2->n;
	u32 *buf = kmalloc(IPC_BUF_LEN, GFP_KERNEL); struct ipc_msg_header *m = (void *)buf; unsigned long fl;
	struct npu_cmd *c, *found; int ret;

	if (!buf) return;
	for (;;) {
		mutex_lock(&s2->ipc_lock); ret = n->state == ST_RUNNING ? ipc_read(n, Q_APPS_RSP, buf) : -EAGAIN; mutex_unlock(&s2->ipc_lock);
		if (ret) { if (ret != -EAGAIN) dev_err(n->dev, "ipc read %d\n", ret); break; }
		if (m->msg_type == NPU_IPC_MSG_GENERAL_NOTIFY) {	/* header, notify_id, num_params, network_hdl, params[] */
			u32 *p = buf + sizeof(*m) / 4, words = m->size > sizeof(*m) ? (m->size - sizeof(*m)) / 4 : 0;
			struct npu_note *e = &n->notes[(atomic_inc_return(&n->nnotes) - 1) % NOTES];
			e->t_us = ktime_us_delta(ktime_get(), n->t_boot);
			e->id = words > 0 ? p[0] : 0; e->nparams = words > 1 ? p[1] : 0; e->hdl = words > 2 ? p[2] : 0;
			e->p0 = words > 3 ? p[3] : 0; e->p1 = words > 4 ? p[4] : 0;
			continue;
		}
		if (m->msg_type == NPU_IPC_MSG_NOTIFY_PWR_DONE) continue;
		found = NULL;
		spin_lock_irqsave(&s2->cmd_lock, fl);
		list_for_each_entry(c, &s2->cmds, list) if (c->trans_id == m->trans_id) { found = c; list_del_init(&c->list); break; }
		spin_unlock_irqrestore(&s2->cmd_lock, fl);
		if (!found) { dev_warn(n->dev, "answer %08x trans %u without a waiting command\n", m->msg_type, m->trans_id); continue; }
		found->status = m->status;
		if (trace_ioctl && found->type == NPU_IPC_CMD_EXECUTE_V2)
			dev_info(n->dev, "exec trans %u answered after %lld us (irqs %d)\n", found->trans_id,
				 ktime_us_delta(ktime_get(), found->t0), atomic_read(&n->ipc_irqs));
		if (m->size > sizeof(*m)) {				/* payload after the header: hdl / stats / params */
			u32 words = (m->size - sizeof(*m)) / 4, *p = buf + sizeof(*m) / 4;
			found->net_hdl = p[0];
			if (m->msg_type == NPU_IPC_MSG_EXECUTE_V2_DONE && words > 1) {
				found->data_len = min_t(u32, (words - 1) * 4, MAX_STATS);
				found->data = kmemdup(p + 1, found->data_len, GFP_KERNEL);
			} else if ((m->msg_type == NPU_IPC_MSG_GET_PROPERTY_DONE || m->msg_type == NPU_IPC_MSG_SET_PROPERTY_DONE) && words >= 3) {
				found->data_len = min_t(u32, (words - 3), 8) * 4;	/* prop_id, num_params, network_hdl, params[] */
				found->data = kmemdup(p + 3, found->data_len, GFP_KERNEL);
			}
		}
		if (found->async) {					/* EXEC_V2 async: event for the client */
			struct npu_client *cl = found->client; struct npu_kevent *e = kzalloc(sizeof(*e), GFP_KERNEL);
			if (e) {
				e->ev.type = MSM_NPU_EVENT_TYPE_EXEC_V2_DONE; e->ev.u.exec_v2_done.network_hdl = found->user_net_hdl;
				e->ev.u.exec_v2_done.exec_result = found->status;
				e->stats = found->data; e->stats_len = min(found->data_len, found->stats_user_size);
				e->ev.u.exec_v2_done.stats_buf_size = e->stats_len; e->stats_user = found->stats_user; found->data = NULL;
				mutex_lock(&cl->lock); list_add_tail(&e->list, &cl->events); mutex_unlock(&cl->lock); wake_up(&cl->wait);
			}
			kfree(found->data); kfree(found);
		} else {
			found->answered = true; complete(&found->done);
		}
	}
	kfree(buf);
	spin_lock_irqsave(&s2->cmd_lock, fl); ret = !list_empty(&s2->cmds); spin_unlock_irqrestore(&s2->cmd_lock, fl);
	if (ret) mod_delayed_work(system_highpri_wq, &s2->poll_work, msecs_to_jiffies(20));
}
static void npu2_poll(struct work_struct *w) { struct npu_stage2 *s2 = container_of(to_delayed_work(w), struct npu_stage2, poll_work); queue_work(system_highpri_wq, &s2->rx_work); }

static struct npu_buf *buf_by_addr(struct npu_client *cl, u64 a, u32 len)
{
	struct npu_buf *b;
	list_for_each_entry(b, &cl->bufs, list) if (a >= b->iova && a + len <= b->iova + b->size) return b;
	return NULL;
}
static struct npu_net *net_by_hdl(struct x1q_npu *n, struct npu_client *cl, u32 hdl)
{
	int i; for (i = 0; i < MAX_NETWORKS; i++) if (n->s2->nets[i].used && n->s2->nets[i].hdl == hdl && n->s2->nets[i].client == cl) return &n->s2->nets[i];
	return NULL;
}

static int ioc_map(struct npu_client *cl, struct msm_npu_map_buf_ioctl *a)
{
	struct x1q_npu *n = cl->n; struct npu_buf *b = kzalloc(sizeof(*b), GFP_KERNEL); struct scatterlist *sg; dma_addr_t next; int i, ret;
	if (!b) return -ENOMEM;
	b->db = dma_buf_get(a->buf_ion_hdl);
	if (IS_ERR(b->db)) { ret = PTR_ERR(b->db); goto free; }
	b->at = dma_buf_attach(b->db, n->dev);
	if (IS_ERR(b->at)) { ret = PTR_ERR(b->at); goto put; }
	b->sgt = dma_buf_map_attachment_unlocked(b->at, DMA_BIDIRECTIONAL);
	if (IS_ERR(b->sgt)) { ret = PTR_ERR(b->sgt); goto detach; }
	b->iova = sg_dma_address(b->sgt->sgl); next = b->iova; b->size = 0;
	for_each_sgtable_dma_sg(b->sgt, sg, i) {		/* the NPU needs one contiguous device range (SMMU) */
		if (sg_dma_address(sg) != next) { ret = -EINVAL; dev_err(n->dev, "buffer not contiguous for the NPU (no SMMU?)\n"); goto unmap; }
		next += sg_dma_len(sg); b->size += sg_dma_len(sg);
	}
	if (b->iova + b->size > SZ_4G) { ret = -ERANGE; goto unmap; }	/* the firmware takes 32-bit addresses */
	b->fd = a->buf_ion_hdl; a->npu_phys_addr = b->iova;
	mutex_lock(&cl->lock); list_add(&b->list, &cl->bufs); mutex_unlock(&cl->lock);
	return 0;
unmap:	dma_buf_unmap_attachment_unlocked(b->at, b->sgt, DMA_BIDIRECTIONAL);
detach:	dma_buf_detach(b->db, b->at);
put:	dma_buf_put(b->db);
free:	kfree(b); return ret;
}
static void buf_release(struct npu_buf *b)
{
	dma_buf_unmap_attachment_unlocked(b->at, b->sgt, DMA_BIDIRECTIONAL); dma_buf_detach(b->db, b->at); dma_buf_put(b->db); kfree(b);
}
static int ioc_unmap(struct npu_client *cl, struct msm_npu_unmap_buf_ioctl *a)
{
	struct npu_buf *b, *t;
	mutex_lock(&cl->lock);
	list_for_each_entry_safe(b, t, &cl->bufs, list) if (b->iova == a->npu_phys_addr && b->fd == a->buf_ion_hdl) {
		list_del(&b->list); mutex_unlock(&cl->lock); buf_release(b); return 0; }
	mutex_unlock(&cl->lock); return -EINVAL;
}

static int fw_prop(struct x1q_npu *n, u32 cmd_type, struct msm_npu_property *p)
{
	struct { struct ipc_cmd_header h; u32 prop_id, num_params, network_hdl, param[8]; } pkt = {};
	u32 np = min_t(u32, p->num_of_params, 8); struct npu_cmd *c = cmd_new(n, cmd_type); int ret;
	if (!c) return -ENOMEM;
	pkt.h = (struct ipc_cmd_header){ sizeof(pkt.h) + 12 + 4 * np, cmd_type, c->trans_id, 0 };
	pkt.prop_id = p->prop_id; pkt.num_params = np; pkt.network_hdl = p->network_hdl; memcpy(pkt.param, p->prop_param, 4 * np);
	ret = npu2_send(n, Q_APPS_EXEC, &pkt) ?: cmd_wait(n, c, "property");
	if (!ret && c->data) memcpy(p->prop_param, c->data, min_t(u32, c->data_len, sizeof(p->prop_param)));
	cmd_free(n, c); return ret;
}

static int ioc_load(struct npu_client *cl, struct msm_npu_load_network_ioctl_v2 *a)
{
	struct x1q_npu *n = cl->n; struct npu_net *net = NULL; struct npu_cmd *c; int i, ret; size_t sz;
	struct { struct ipc_cmd_header h; u32 network_id, buf_size, address, num_layers, num_patch; struct msm_npu_patch_info_v2 p[]; } *pkt;

	if (a->patch_info_num > MAX_PATCH) return -EINVAL;
	mutex_lock(&cl->lock); i = !!buf_by_addr(cl, a->buf_phys_addr, a->first_block_size); mutex_unlock(&cl->lock);
	if (!i) { dev_err(n->dev, "load: address %llx not mapped by this client\n", a->buf_phys_addr); return -EINVAL; }
	sz = sizeof(*pkt) + a->patch_info_num * sizeof(pkt->p[0]);
	pkt = kzalloc(sz, GFP_KERNEL); if (!pkt) return -ENOMEM;
	if (a->patch_info_num && copy_from_user(pkt->p, u64_to_user_ptr(a->patch_info), a->patch_info_num * sizeof(pkt->p[0]))) { kfree(pkt); return -EFAULT; }
	mutex_lock(&n->lock);
	for (i = 0; i < MAX_NETWORKS; i++) if (!n->s2->nets[i].used) { net = &n->s2->nets[i]; break; }
	if (!net) { mutex_unlock(&n->lock); kfree(pkt); return -EBUSY; }
	*net = (struct npu_net){ .used = true, .id = i + 1, .num_layers = a->num_layers, .phys = a->buf_phys_addr, .client = cl };
	mutex_unlock(&n->lock);
	c = cmd_new(n, NPU_IPC_CMD_LOAD_V2);
	if (!c) { net->used = false; kfree(pkt); return -ENOMEM; }
	pkt->h = (struct ipc_cmd_header){ sz, NPU_IPC_CMD_LOAD_V2, c->trans_id, a->flags };
	pkt->network_id = net->id; pkt->buf_size = a->first_block_size; pkt->address = (u32)a->buf_phys_addr;
	pkt->num_layers = a->num_layers; pkt->num_patch = a->patch_info_num;
	ret = npu2_send(n, Q_APPS_EXEC, pkt) ?: cmd_wait(n, c, "load network");
	if (!ret) { net->hdl = c->net_hdl; a->network_hdl = net->hdl; }
	else { dev_err(n->dev, "load network: %d (fw status %d)\n", ret, c->status); net->used = false; }
	cmd_free(n, c); kfree(pkt); return ret;
}

static int unload_net(struct x1q_npu *n, struct npu_net *net)
{
	struct { struct ipc_cmd_header h; u32 network_hdl; } pkt; struct npu_cmd *c = cmd_new(n, NPU_IPC_CMD_UNLOAD); int ret;
	if (!c) return -ENOMEM;
	pkt.h = (struct ipc_cmd_header){ sizeof(pkt), NPU_IPC_CMD_UNLOAD, c->trans_id, 0 }; pkt.network_hdl = net->hdl;
	ret = npu2_send(n, Q_APPS_EXEC, &pkt) ?: cmd_wait(n, c, "unload network");
	cmd_free(n, c); net->used = false; return ret;
}

static int ioc_exec(struct npu_client *cl, struct msm_npu_exec_network_ioctl_v2 *a)
{
	struct x1q_npu *n = cl->n; struct npu_net *net = net_by_hdl(n, cl, a->network_hdl); struct npu_cmd *c; int i, ret; size_t sz;
	struct msm_npu_patch_buf_info *pb;
	struct { struct ipc_cmd_header h; u32 network_hdl, num_patch; struct { u32 value, id; } p[]; } *pkt;

	if (!net) return -EINVAL;
	if (a->patch_buf_info_num > MAX_PATCH || a->stats_buf_size > MAX_STATS) return -EINVAL;
	if (net->async && !a->async) return -EINVAL;
	pb = kcalloc(a->patch_buf_info_num ?: 1, sizeof(*pb), GFP_KERNEL);
	sz = sizeof(*pkt) + a->patch_buf_info_num * sizeof(pkt->p[0]); pkt = kzalloc(sz, GFP_KERNEL);
	if (!pb || !pkt) { kfree(pb); kfree(pkt); return -ENOMEM; }
	if (a->patch_buf_info_num && copy_from_user(pb, u64_to_user_ptr(a->patch_buf_info), a->patch_buf_info_num * sizeof(*pb))) { ret = -EFAULT; goto out; }
	for (i = 0; i < a->patch_buf_info_num; i++) { pkt->p[i].value = (u32)pb[i].buf_phys_addr; pkt->p[i].id = pb[i].buf_id; }
	net->async = !!a->async;
	c = cmd_new(n, NPU_IPC_CMD_EXECUTE_V2); if (!c) { ret = -ENOMEM; goto out; }
	c->async = net->async; c->client = cl; c->user_net_hdl = a->network_hdl; c->stats_user = a->stats_buf_addr; c->stats_user_size = a->stats_buf_size;
	pkt->h = (struct ipc_cmd_header){ sz, NPU_IPC_CMD_EXECUTE_V2, c->trans_id, a->flags };
	pkt->network_hdl = net->hdl; pkt->num_patch = a->patch_buf_info_num;
	c->t0 = ktime_get(); ret = npu2_send(n, Q_APPS_EXEC, pkt);
	if (ret || c->async) { if (ret) cmd_free(n, c); goto out; }	/* async: the rx work frees it and queues the event */
	ret = cmd_wait(n, c, "execute network");
	a->stats_buf_size = min(c->data_len, a->stats_buf_size);
	if (c->answered && a->stats_buf_size && copy_to_user(u64_to_user_ptr(a->stats_buf_addr), c->data, a->stats_buf_size)) a->stats_buf_size = 0;
	if (ret) dev_err(n->dev, "execute network: %d (fw status %d)\n", ret, c->status);
	cmd_free(n, c);
out:	kfree(pb); kfree(pkt); return ret;
}

static int ioc_event(struct npu_client *cl, struct msm_npu_event *ev)
{
	struct npu_kevent *e;
	if (trace_ioctl) dev_info(cl->n->dev, "receive_event\n");
	mutex_lock(&cl->lock);
	e = list_first_entry_or_null(&cl->events, struct npu_kevent, list);
	if (e) list_del(&e->list);
	mutex_unlock(&cl->lock);
	if (!e) return -EINVAL;				/* msm_npu: empty list -> -EINVAL */
	*ev = e->ev;
	if (e->stats_len && copy_to_user(u64_to_user_ptr(e->stats_user), e->stats, e->stats_len)) ev->u.exec_v2_done.stats_buf_size = 0;
	kfree(e->stats); kfree(e); return 0;
}

static int ioc_prop(struct npu_client *cl, unsigned int cmd, struct msm_npu_property *p)
{
	struct x1q_npu *n = cl->n;
	if (cmd == MSM_NPU_SET_PROP) {
		if (p->prop_id == PROP_ID_FW_STATE || p->prop_id == PROP_ID_PERF_MODE) return 0;	/* fixed level, fw always on */
		return fw_prop(n, NPU_IPC_CMD_SET_PROPERTY, p);
	}
	switch (p->prop_id) {
	case PROP_ID_FW_STATE: p->prop_param[0] = n->state == ST_RUNNING ? 2 : 0; return 0;	/* FW_ENABLED */
	case PROP_ID_PERF_MODE: p->prop_param[0] = n->level + 1; return 0;
	case PROP_ID_PERF_MODE_MAX: p->prop_param[0] = 5; return 0;
	case PROP_ID_DRV_VERSION: p->prop_param[0] = 0; return 0;
	case PROP_ID_HARDWARE_VERSION: p->prop_param[0] = n->hw_version; return 0;
	case PROP_ID_IPC_QUEUE_INFO: if (p->prop_param[0] >= NUM_Q) return -EINVAL; p->prop_param[1] = q_size[p->prop_param[0]]; return 0;
	case PROP_ID_DRV_FEATURE: p->prop_param[0] = MSM_NPU_FEATURE_MULTI_EXECUTE | MSM_NPU_FEATURE_ASYNC_EXECUTE; return 0;
	}
	return fw_prop(n, NPU_IPC_CMD_GET_PROPERTY, p);
}

static long npu2_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct npu_client *cl = f->private_data; void __user *u = (void __user *)arg; int ret;
	union { struct msm_npu_get_info_ioctl info; struct msm_npu_map_buf_ioctl map; struct msm_npu_unmap_buf_ioctl unmap;
		struct msm_npu_load_network_ioctl_v2 load; struct msm_npu_unload_network_ioctl unload;
		struct msm_npu_exec_network_ioctl_v2 exec; struct msm_npu_event ev; struct msm_npu_property prop; } a;

	if (_IOC_SIZE(cmd) > sizeof(a)) return -ENOTTY;
	if ((_IOC_DIR(cmd) & _IOC_WRITE) && copy_from_user(&a, u, _IOC_SIZE(cmd))) return -EFAULT;
	switch (cmd) {
	case MSM_NPU_GET_INFO: a.info.firmware_version = FIRMWARE_VERSION; a.info.flags = 0; ret = 0; break;
	case MSM_NPU_MAP_BUF: ret = ioc_map(cl, &a.map); break;
	case MSM_NPU_UNMAP_BUF: ret = ioc_unmap(cl, &a.unmap); break;
	case MSM_NPU_LOAD_NETWORK_V2: ret = ioc_load(cl, &a.load); break;
	case MSM_NPU_UNLOAD_NETWORK: {
		struct npu_net *net = net_by_hdl(cl->n, cl, a.unload.network_hdl); ret = net ? unload_net(cl->n, net) : -EINVAL; break; }
	case MSM_NPU_EXEC_NETWORK_V2: ret = ioc_exec(cl, &a.exec); break;
	case MSM_NPU_RECEIVE_EVENT: ret = ioc_event(cl, &a.ev); break;
	case MSM_NPU_GET_PROP: case MSM_NPU_SET_PROP: ret = ioc_prop(cl, cmd, &a.prop);
		if (trace_ioctl) dev_info(cl->n->dev, "%s prop %#x -> %d params %u %#x %#x %#x\n", cmd == MSM_NPU_GET_PROP ? "get" : "set",
					  a.prop.prop_id, ret, a.prop.num_of_params, a.prop.prop_param[0], a.prop.prop_param[1], a.prop.prop_param[2]);
		break;
	default: dev_dbg(cl->n->dev, "ioctl %08x not supported\n", cmd); return -ENOTTY;
	}
	/* msm_npu copies GET_PROP back although it is _IOW; libnpu relies on that */
	if (!ret && (cmd == MSM_NPU_GET_PROP || (_IOC_DIR(cmd) & _IOC_READ)) && copy_to_user(u, &a, _IOC_SIZE(cmd))) return -EFAULT;
	return ret;
}

static __poll_t npu2_poll_fop(struct file *f, struct poll_table_struct *p)
{
	struct npu_client *cl = f->private_data; __poll_t r = 0;
	poll_wait(f, &cl->wait, p);
	mutex_lock(&cl->lock); if (!list_empty(&cl->events)) r = EPOLLIN | EPOLLRDNORM; mutex_unlock(&cl->lock);
	return r;
}

static int npu2_open(struct inode *i, struct file *f)
{
	struct npu_stage2 *s2 = container_of(f->private_data, struct npu_stage2, misc); struct x1q_npu *n = s2->n;
	struct npu_client *cl; int ret;

	mutex_lock(&n->lock);
	ret = n->state == ST_RUNNING ? 0 : step_boot(n);	/* power, firmware, boot on first use */
	if (!ret && !n->hw_version) n->hw_version = rd(n, NPU_HW_VERSION_REG);
	if (!ret) s2->clients++;
	mutex_unlock(&n->lock);
	if (ret) return ret;
	cl = kzalloc(sizeof(*cl), GFP_KERNEL);
	if (!cl) { mutex_lock(&n->lock); s2->clients--; mutex_unlock(&n->lock); return -ENOMEM; }
	cl->n = n; mutex_init(&cl->lock); INIT_LIST_HEAD(&cl->bufs); INIT_LIST_HEAD(&cl->events); init_waitqueue_head(&cl->wait);
	f->private_data = cl;
	return 0;
}

static int npu2_release(struct inode *i, struct file *f)
{
	struct npu_client *cl = f->private_data; struct x1q_npu *n = cl->n; struct npu_buf *b, *tb; struct npu_kevent *e, *te; int k;

	for (k = 0; k < MAX_NETWORKS; k++) if (n->s2->nets[k].used && n->s2->nets[k].client == cl) unload_net(n, &n->s2->nets[k]);
	list_for_each_entry_safe(b, tb, &cl->bufs, list) { list_del(&b->list); buf_release(b); }
	list_for_each_entry_safe(e, te, &cl->events, list) { list_del(&e->list); kfree(e->stats); kfree(e); }
	mutex_lock(&n->lock); n->s2->clients--; mutex_unlock(&n->lock);
	kfree(cl); return 0;
}

static const struct file_operations npu2_fops = {
	.owner = THIS_MODULE, .open = npu2_open, .release = npu2_release, .unlocked_ioctl = npu2_ioctl,
	.compat_ioctl = npu2_ioctl, .poll = npu2_poll_fop,
};

static int npu2_init(struct x1q_npu *n)
{
	struct npu_stage2 *s2 = devm_kzalloc(n->dev, sizeof(*s2), GFP_KERNEL); int ret;
	if (!s2) return -ENOMEM;
	s2->n = n; spin_lock_init(&s2->cmd_lock); INIT_LIST_HEAD(&s2->cmds); mutex_init(&s2->ipc_lock);
	INIT_WORK(&s2->rx_work, npu2_rx); INIT_DELAYED_WORK(&s2->poll_work, npu2_poll);
	s2->misc = (struct miscdevice){ .minor = MISC_DYNAMIC_MINOR, .name = "msm_npu", .fops = &npu2_fops, .mode = 0666, .parent = n->dev };
	n->s2 = s2;
	ret = dma_set_mask_and_coherent(n->dev, DMA_BIT_MASK(32));	/* the firmware takes 32-bit buffer addresses */
	if (ret) dev_warn(n->dev, "32-bit DMA mask: %d\n", ret);
	if (!device_iommu_mapped(n->dev)) dev_warn(n->dev, "no SMMU for the NPU: MAP_BUF needs physically contiguous buffers\n");
	ret = misc_register(&s2->misc);
	if (ret) n->s2 = NULL;
	return ret;
}
static void npu2_exit(struct x1q_npu *n)
{
	if (!n->s2) return;
	misc_deregister(&n->s2->misc); cancel_delayed_work_sync(&n->s2->poll_work); cancel_work_sync(&n->s2->rx_work);
}
