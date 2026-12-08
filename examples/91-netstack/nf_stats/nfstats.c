// SPDX-License-Identifier: GPL-2.0
/*
 * nfstats.c - netfilter hooks the 7.3 way.
 *
 * One nf_hook_ops per IPv4 hook (PRE_ROUTING ... POST_ROUTING), registered
 * in every network namespace through pernet_operations. Each hook counts
 * packets per protocol in per-CPU counters; the LOCAL_IN hook also drops
 * UDP datagrams sent to port "drop_port". The counters of the current
 * namespace are shown in /proc/net/nfstats.
 */
#include <linux/module.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/percpu.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <net/ip.h>
#include <net/net_namespace.h>
#include <net/netns/generic.h>

static ushort drop_port = 9999;
module_param(drop_port, ushort, 0644);
MODULE_PARM_DESC(drop_port, "UDP destination port dropped at LOCAL_IN (0: none)");

static int priority = NF_IP_PRI_FILTER - 10;
module_param(priority, int, 0444);
MODULE_PARM_DESC(priority, "hook priority (lower runs first)");

enum { P_ICMP, P_TCP, P_UDP, P_OTHER, P_DROP, P_MAX };
static const char *const proto_name[P_MAX] = {
	"icmp", "tcp", "udp", "other", "dropped"
};
static const char *const hook_name[NF_INET_NUMHOOKS] = {
	"PRE_ROUTING", "LOCAL_IN", "FORWARD", "LOCAL_OUT", "POST_ROUTING"
};

struct nfstats_cnt {
	u64 c[NF_INET_NUMHOOKS][P_MAX];
};

struct nfstats_net {
	struct nfstats_cnt __percpu *cnt;
	struct nf_hook_ops ops[NF_INET_NUMHOOKS];
};

static unsigned int nfstats_net_id __read_mostly;

static unsigned int nfstats_hook(void *priv, struct sk_buff *skb,
				 const struct nf_hook_state *state)
{
	struct nfstats_net *nn = priv;
	const struct iphdr *iph = ip_hdr(skb);
	struct udphdr _uh;
	const struct udphdr *uh;
	int p;

	switch (iph->protocol) {
	case IPPROTO_ICMP:
		p = P_ICMP;
		break;
	case IPPROTO_TCP:
		p = P_TCP;
		break;
	case IPPROTO_UDP:
		p = P_UDP;
		break;
	default:
		p = P_OTHER;
	}
	/* Hooks run in softirq or process context with BHs off: this_cpu ops
	 * are safe and need no lock. */
	this_cpu_inc(nn->cnt->c[state->hook][p]);

	if (p != P_UDP || state->hook != NF_INET_LOCAL_IN || !drop_port)
		return NF_ACCEPT;
	if (ip_is_fragment(iph) && (iph->frag_off & htons(IP_OFFSET)))
		return NF_ACCEPT;	/* not the first fragment: no UDP header */
	/* The header may sit in a paged fragment: never dereference blindly. */
	uh = skb_header_pointer(skb, ip_hdrlen(skb), sizeof(_uh), &_uh);
	if (!uh || ntohs(uh->dest) != drop_port)
		return NF_ACCEPT;

	this_cpu_inc(nn->cnt->c[state->hook][P_DROP]);
	net_info_ratelimited("nfstats: drop UDP %pI4:%u -> %pI4:%u on %s\n",
			     &iph->saddr, ntohs(uh->source), &iph->daddr,
			     ntohs(uh->dest), state->in ? state->in->name : "?");
	return NF_DROP;
}

static int nfstats_show(struct seq_file *m, void *v)
{
	struct net *net = seq_file_single_net(m);
	struct nfstats_net *nn = net_generic(net, nfstats_net_id);
	int h, p, cpu;

	seq_printf(m, "%-13s", "hook");
	for (p = 0; p < P_MAX; p++)
		seq_printf(m, " %8s", proto_name[p]);
	seq_putc(m, '\n');
	for (h = 0; h < NF_INET_NUMHOOKS; h++) {
		seq_printf(m, "%-13s", hook_name[h]);
		for (p = 0; p < P_MAX; p++) {
			u64 sum = 0;

			for_each_possible_cpu(cpu)
				sum += per_cpu_ptr(nn->cnt, cpu)->c[h][p];
			seq_printf(m, " %8llu", sum);
		}
		seq_putc(m, '\n');
	}
	return 0;
}

static int __net_init nfstats_net_init(struct net *net)
{
	struct nfstats_net *nn = net_generic(net, nfstats_net_id);
	int h, err;

	nn->cnt = alloc_percpu(struct nfstats_cnt);
	if (!nn->cnt)
		return -ENOMEM;
	for (h = 0; h < NF_INET_NUMHOOKS; h++) {
		nn->ops[h] = (struct nf_hook_ops) {
			.hook		= nfstats_hook,
			.priv		= nn,
			.pf		= NFPROTO_IPV4,
			.hooknum	= h,
			.priority	= priority,
		};
	}
	err = nf_register_net_hooks(net, nn->ops, NF_INET_NUMHOOKS);
	if (err)
		goto free;
	if (!proc_create_net_single("nfstats", 0444, net->proc_net,
				    nfstats_show, NULL)) {
		err = -ENOMEM;
		goto unreg;
	}
	return 0;
unreg:
	nf_unregister_net_hooks(net, nn->ops, NF_INET_NUMHOOKS);
free:
	free_percpu(nn->cnt);
	return err;
}

static void __net_exit nfstats_net_exit(struct net *net)
{
	struct nfstats_net *nn = net_generic(net, nfstats_net_id);

	remove_proc_entry("nfstats", net->proc_net);
	/* Waits for an RCU grace period: no hook runs after this returns. */
	nf_unregister_net_hooks(net, nn->ops, NF_INET_NUMHOOKS);
	free_percpu(nn->cnt);
}

static struct pernet_operations nfstats_net_ops = {
	.init	= nfstats_net_init,
	.exit	= nfstats_net_exit,
	.id	= &nfstats_net_id,
	.size	= sizeof(struct nfstats_net),
};

static int __init nfstats_init(void)
{
	int err = register_pernet_subsys(&nfstats_net_ops);

	if (!err)
		pr_info("nfstats: hooks registered, priority %d, drop UDP port %u\n",
			priority, drop_port);
	return err;
}

static void __exit nfstats_exit(void)
{
	unregister_pernet_subsys(&nfstats_net_ops);
	pr_info("nfstats: unloaded\n");
}

module_init(nfstats_init);
module_exit(nfstats_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Count IPv4 packets per netfilter hook, drop one UDP port");
