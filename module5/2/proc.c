#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>

#define PROC_NAME "proc"
#define MSG_SIZE  10
#define ACCESS_RIGHTS 0666

static char *msg;
static size_t len;
static struct proc_dir_entry *entry;
static DEFINE_MUTEX(msg_lock);

static ssize_t read_proc(struct file *filp, char *buf,
                         size_t count, loff_t *offp)
{
	ssize_t ret;

	mutex_lock(&msg_lock);

	if (*offp >= len) {          // всё уже прочитано, EOF
		ret = 0;
		goto out;
	}
	if (count > len - *offp)     // не читаем больше, чем осталось 
		count = len - *offp;

	if (copy_to_user(buf, msg + *offp, count)) {
		ret = -EFAULT;
		goto out;
	}

	*offp += count;              // сдвигаем позицию
	ret = count;
out:
	mutex_unlock(&msg_lock);
	return ret;
}

static ssize_t write_proc(struct file *filp, const char __user *buf,
                          size_t count, loff_t *offp)
{
	if (count > MSG_SIZE)
		return -EINVAL;

	mutex_lock(&msg_lock);
	if (copy_from_user(msg, buf, count)) {
		mutex_unlock(&msg_lock);
		return -EFAULT;
	}
	len = count;
	mutex_unlock(&msg_lock);
	return count;
}

static const struct proc_ops proc_fops = {
	proc_read : read_proc,
	proc_write : write_proc,
};
static int create_new_proc_entry(void)
{
    msg = kzalloc(MSG_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;

	entry = proc_create(PROC_NAME, ACCESS_RIGHTS, NULL, &proc_fops);
	if (!entry) {
		kfree(msg);
		return -ENOMEM;
	}
	return 0;
}
static int proc_init(void)
{
	return create_new_proc_entry();
}

static void proc_cleanup(void)
{
	proc_remove(entry);
	kfree(msg);
}

module_init(proc_init);
module_exit(proc_cleanup);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Fantomas");
