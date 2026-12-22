#include<linux/kernel.h>
#include<linux/module.h>
#include<linux/netfilter_ipv4.h>
#include<linux/skbuff.h>
#include<linux/ip.h>
#include<linux/inet.h>
#include<linux/kobject.h>
#include<linux/sysfs.h>
#include<linux/string.h>
#include<linux/ctype.h>
#include<linux/spinlock.h>

MODULE_AUTHOR("Nick Chi");
MODULE_DESCRIPTION("Basic netfilter module");
MODULE_LICENSE("GPL");

#define MAX_IPS 10
#define MODULE_NAME_IN_SYSFS "netfilter"

static __be32 blacklist[MAX_IPS];
static int blacklist_len;
static DEFINE_SPINLOCK(blacklist_lock);

static struct nf_hook_ops nfout;

static unsigned int hook_func_out(void *priv, struct sk_buff *skb, const struct nf_hook_state *state)

{

    struct iphdr *ip_header;
    unsigned int verdict = NF_ACCEPT;
    int i =0;

    ip_header = (struct iphdr *)skb_network_header(skb);

    spin_lock_bh(&blacklist_lock);
    for (i = 0; i < blacklist_len; i++) {
        if (ip_header->daddr == blacklist[i]) {
            verdict = NF_DROP;
            break;
        }
    }
    spin_unlock_bh(&blacklist_lock);

    if (verdict == NF_DROP)
        pr_info_ratelimited("%s: dropped packet to %pI4\n",   // вместо printk, чтобы не забивался лог, если на заблокированный адрес 
                    MODULE_NAME_IN_SYSFS, &ip_header->daddr); // будет много пакетов
    return verdict;
}

static struct kobject *example_kobject;

static ssize_t foo_show(struct kobject *kobj, struct kobj_attribute *attr,
                      char *buf)
{
        int i, len = 0;

        spin_lock_bh(&blacklist_lock);
        for (i = 0; i < blacklist_len; i++)
                len += sprintf(buf + len, "%pI4\n", &blacklist[i]);
        spin_unlock_bh(&blacklist_lock);

        return len;
}

static int update_list(const char *p, __be32 *list, int n)
{
        const char *end = NULL;
        __be32 ip =0;
        bool del =0;
        int i =0;
 
        if (sysfs_streq(p, "clear"))
            return 0;
 
        while (*(p = skip_spaces(p)))
        {
            del = (*p == '-');
            if (del)
                p++;
 
            if (!in4_pton(p, -1, (u8 *)&ip, -1, &end) || (*end && !isspace(*end)))
                return -EINVAL;
            p = end;
 
            for (i = 0; i < n; i++) // находим индекс ip адреса если он суетсвует
                if (list[i] == ip)
                    break;
 
            if (del)
            {
                if (i < n) // если работаем на удаление и при этом ip найден - вставляем на его место ip из конца массива, а размер --
                    list[i] = list[--n];
                else
                    return -ENOKEY; // ошибку больше используют в контексте криптографии, но более подходящего ничего не нашел
            }
            else if (i == n) // если на добавление и при этом такого айпишника не найдено
            {
                if (n >= MAX_IPS)
                    return -ENOSPC;
                list[n++] = ip;
            }
        }
 
        return n;
}
 
static ssize_t foo_store(struct kobject *kobj, struct kobj_attribute *attr,
                      const char *buf, size_t count)
{
        __be32 tmp[MAX_IPS];
 
        spin_lock_bh(&blacklist_lock);
        memcpy(tmp, blacklist, sizeof(tmp));
        int n = update_list(buf, tmp, blacklist_len);
        if (n >= 0)
        {
            memcpy(blacklist, tmp, sizeof(tmp));
            blacklist_len = n;
        }
        spin_unlock_bh(&blacklist_lock);
 
        return n < 0 ? n : count;
}

static struct kobj_attribute foo_attribute = __ATTR(blacklist, 0644, foo_show,
                                                   foo_store);

static int __init sys_init (void)
{
        int error = 0;

        pr_debug("%s: Module initialized successfully \n", MODULE_NAME_IN_SYSFS);

        example_kobject = kobject_create_and_add(MODULE_NAME_IN_SYSFS,
                                                 kernel_kobj);
        if(!example_kobject)
                return -ENOMEM;

        error = sysfs_create_file(example_kobject, &foo_attribute.attr);
        if (error) {
                pr_debug("failed to create the foo file in /sys/kernel/%s \n", MODULE_NAME_IN_SYSFS);
                kobject_put(example_kobject);
        }

        return error;
}

static void sys_exit (void)
{
        pr_debug ("%s: Module un initialized successfully \n", MODULE_NAME_IN_SYSFS);
        kobject_put(example_kobject);
}

static int __init init_main(void)
{
    int error = 0;

    error = sys_init();
    if (error)
        return error;

    nfout.hook     = hook_func_out;
    nfout.hooknum  = NF_INET_LOCAL_OUT;
    nfout.pf       = PF_INET;
    nfout.priority = NF_IP_PRI_FIRST;
    error = nf_register_net_hook(&init_net, &nfout);
    if (error)
        sys_exit();

    return error;
}



static void __exit cleanup_main(void)
{
    nf_unregister_net_hook(&init_net, &nfout);
    sys_exit();
}
module_init(init_main);
module_exit(cleanup_main);