// SPDX-License-Identifier: GPL-2.0
/*
 * netnotify.c - follow the life of network devices with a netdevice
 *               notifier (register_netdevice_notifier()), printing each
 *               event and the device's registration state (dev->reg_state).
 *
 * Tested on Linux 7.3.8.
 */
#include <linux/module.h>
#include <linux/netdevice.h>

static char *match = "vnic";
module_param(match, charp, 0444);
MODULE_PARM_DESC(match, "Only report devices whose name starts with this");

static const char *const reg_names[] = {
	[NETREG_UNINITIALIZED]	= "UNINITIALIZED",
	[NETREG_REGISTERED]	= "REGISTERED",
	[NETREG_UNREGISTERING]	= "UNREGISTERING",
	[NETREG_UNREGISTERED]	= "UNREGISTERED",
	[NETREG_RELEASED]	= "RELEASED",
	[NETREG_DUMMY]		= "DUMMY",
};

static int netnotify_event(struct notifier_block *nb, unsigned long event,
			   void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (strncmp(dev->name, match, strlen(match)))
		return NOTIFY_DONE;
	pr_info("netnotify: %-8s %-22s reg_state=%s flags=%#x netns=%u\n",
		dev->name, netdev_cmd_to_name(event),
		dev->reg_state < ARRAY_SIZE(reg_names) ?
			reg_names[dev->reg_state] : "?",
		dev->flags, dev_net(dev)->ns.inum);
	return NOTIFY_DONE;
}

static struct notifier_block netnotify_nb = {
	.notifier_call = netnotify_event,
};

static int __init netnotify_init(void)
{
	/* Replays NETDEV_REGISTER (and NETDEV_UP) for existing devices. */
	return register_netdevice_notifier(&netnotify_nb);
}

static void __exit netnotify_exit(void)
{
	unregister_netdevice_notifier(&netnotify_nb);
}

module_init(netnotify_init);
module_exit(netnotify_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Print netdevice notifier events and reg_state");
