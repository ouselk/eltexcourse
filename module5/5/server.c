#include <linux/module.h>
#include <net/sock.h>
#include <linux/netlink.h>
#include <linux/skbuff.h>
#include <net/net_namespace.h>

#define NETLINK_USER 31
#define SERVER_MODULE_NAME "SERVER"

struct sock *nl_sk = NULL;

static void hello_nl_recv_msg(struct sk_buff *skb)
{

    struct nlmsghdr *nlh;
    int pid;
    struct sk_buff *skb_out;
    const char msg[] = "приветик";
    int msg_size = sizeof(msg);
    int res;

    printk(KERN_INFO "%s: Entering: %s\n", SERVER_MODULE_NAME, __FUNCTION__);


    nlh = (struct nlmsghdr *)skb->data;
    if (!nlmsg_ok(nlh, skb->len))
    {
        printk(KERN_ERR "%s: что-то не так с размером", SERVER_MODULE_NAME);
        return;
    }
    printk(KERN_INFO "%s: Netlink received msg payload: %.*s\n", SERVER_MODULE_NAME,  nlmsg_len(nlh), (char *)nlmsg_data(nlh));
    pid = nlh->nlmsg_pid; /*pid of sending process */

    skb_out = nlmsg_new(msg_size, 0);

    if (!skb_out)
    {

        printk(KERN_ERR "%sFailed to allocate new skb\n", SERVER_MODULE_NAME);
        return;

    }
    nlh = nlmsg_put(skb_out, 0, 0, NLMSG_DONE, msg_size, 0);
    if (!nlh)
    {
        printk(KERN_ERR "%s: не получилось сделать заголовок для ответа\n", SERVER_MODULE_NAME);
        nlmsg_free(skb_out);
        return;
    }
    NETLINK_CB(skb_out).dst_group = 0; /* not in mcast group */
        strncpy(nlmsg_data(nlh), msg, msg_size);

    res = nlmsg_unicast(nl_sk, skb_out, pid);
    if (res < 0)
        printk(KERN_INFO "%s: Error while sending bak to user\n", SERVER_MODULE_NAME);
}

struct netlink_kernel_cfg cfg = {
   .groups  = 1,
   .input = hello_nl_recv_msg,
};

static int __init hello_init(void)
{

    printk("%s,Entering: %s\n", SERVER_MODULE_NAME, __FUNCTION__);
    nl_sk = netlink_kernel_create(&init_net, NETLINK_USER, &cfg);

    if (!nl_sk)
    {
        printk(KERN_ALERT "%s: Error creating socket.\n", SERVER_MODULE_NAME);
        return -ENOMEM;
    }

    return 0;
}

static void __exit hello_exit(void)
{

    printk(KERN_INFO "%s:, exiting hello module\n", SERVER_MODULE_NAME);
    netlink_kernel_release(nl_sk);
}
module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
