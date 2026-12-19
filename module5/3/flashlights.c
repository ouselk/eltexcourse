
#include <linux/module.h>
#include <linux/configfs.h>
#include <linux/init.h>
#include <linux/tty.h>          /* For fg_console, MAX_NR_CONSOLES */
#include <linux/kd.h>           /* For KDSETLED */
#include <linux/vt.h>
#include <linux/console_struct.h>       /* For vc_cons */
#include <linux/vt_kern.h>
#include <linux/timer.h>

#include <linux/printk.h> 
#include <linux/kobject.h> 
#include <linux/sysfs.h> 
#include <linux/fs.h> 
#include <linux/string.h>

MODULE_DESCRIPTION("Example module illustrating the use of Keyboard LEDs.");
MODULE_LICENSE("GPL");
struct timer_list my_timer;
struct tty_driver *my_driver;
static int _kbledstatus = 0;
static int leds_code = 0;
#define BLINK_DELAY   (HZ/5)
#define ALL_LEDS_ON   0x07
#define RESTORE_LEDS  0xFF
#define MODULE_NAME_IN_SYSFS "flashlights"
#define VAR_SYSFS_ACCESS_RIGHTS 0664

static struct kobject *example_kobject;

static ssize_t foo_show(struct kobject *kobj, struct kobj_attribute *attr,
                      char *buf)
{
        return sprintf(buf, "%d\n", leds_code);
}

static ssize_t foo_store(struct kobject *kobj, struct kobj_attribute *attr,
                      const char *buf, size_t count)
{
        int templc = leds_code;
        int c = sscanf(buf, "%d", &templc);
        if (c<=0 || templc<0 || templc>7)
        {
            return -EINVAL;
        }
        leds_code=templc;
        
        return count;
}
static struct kobj_attribute foo_attribute = __ATTR(leds_code, VAR_SYSFS_ACCESS_RIGHTS, foo_show,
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
        }

        return error;
}

static void sys_exit (void)
{
        pr_debug ("%s: Module un initialized successfully \n", MODULE_NAME_IN_SYSFS);
        kobject_put(example_kobject);
}

static void my_timer_func(struct timer_list *ptr)
{
        int *pstatus = &_kbledstatus;
        if (*pstatus == leds_code)
                *pstatus = RESTORE_LEDS;
        else
                *pstatus = leds_code;
        if (!my_driver)
        {
                return;
        }
        (my_driver->ops->ioctl) (vc_cons[fg_console].d->port.tty, KDSETLED,
                            *pstatus);
        my_timer.expires = jiffies + BLINK_DELAY;
        add_timer(&my_timer);
}
static int __init kbleds_init(void)
{
        int i;
        printk(KERN_INFO "%s: kbleds: loading\n", MODULE_NAME_IN_SYSFS);
        printk(KERN_INFO "%s: kbleds: fgconsole is %x\n", MODULE_NAME_IN_SYSFS, fg_console);
        for (i = 0; i < MAX_NR_CONSOLES; i++) {
                if (!vc_cons[i].d)
                        break;
                printk(KERN_INFO "%s: poet_atkm: console[%i/%i] #%i, tty %lx\n", MODULE_NAME_IN_SYSFS, i,
                       MAX_NR_CONSOLES, vc_cons[i].d->vc_num,
                       (unsigned long)vc_cons[i].d->port.tty);
        }
        printk(KERN_INFO "%s: kbleds: finished scanning consoles\n", MODULE_NAME_IN_SYSFS);
        my_driver = vc_cons[fg_console].d->port.tty->driver;
        if (!my_driver)
        {
                return -ENODEV;
        }
        /*
         * Set up the LED blink timer the first time
         */

        timer_setup(&my_timer, my_timer_func, 0);
        my_timer.expires = jiffies + BLINK_DELAY;
        add_timer(&my_timer);
        return 0;
}
static void kbleds_cleanup(void)
{
        printk(KERN_INFO "%s: kbleds: unloading...\n", MODULE_NAME_IN_SYSFS);
        del_timer(&my_timer);
        (my_driver->ops->ioctl) (vc_cons[fg_console].d->port.tty, KDSETLED,
                            RESTORE_LEDS);
}

static int __init flashlight_init(void)
{
    int ret = sys_init();
    if (ret)
        return ret;

    ret = kbleds_init();
        if (ret)
                sys_exit();
    return ret;
}

static void __exit flashlight_cleanup(void)
{
    kbleds_cleanup();
    sys_exit();
}

module_init(flashlight_init);
module_exit(flashlight_cleanup);