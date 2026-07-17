#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/kprobes.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/cputime.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/mm.h>
#include <linux/ktime.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/ioctl.h>

#define PROC_NAME "procmon"
#define DEVICE_NAME "procmonctl"
#define SIZE 8192
#define MAX_EVENTS 50
#define SAMPLE_INTERVAL_MS 1000
#define EVENT_NAME_LEN 128
#define PROCMON_IOCTL_BASE 'p' 
#define PROCMON_IOCTL_ENABLE  _IO(PROCMON_IOCTL_BASE, 1)
#define PROCMON_IOCTL_DISABLE _IO(PROCMON_IOCTL_BASE, 2)
#define PROCMON_IOCTL_CLEAR   _IO(PROCMON_IOCTL_BASE, 3)

static struct proc_dir_entry *proc_entry;
static int monitoring_enabled = 0;
static long fork_count = 0;
static long exec_count = 0;
static long exit_count = 0;
static long sample_count = 0;      
static int last_process_count = 0;  
static unsigned long last_total_rss_pages = 0; 
static u64 last_total_user_time_ns = 0;
static u64 last_total_system_time_ns = 0;    
static int stored_events = 0;

enum proc_event_type {
    EVENT_FORK = 1,
    EVENT_EXEC = 2,
    EVENT_EXIT = 3
};

struct proc_event {
    enum proc_event_type type;
    pid_t pid;
    pid_t ppid;
    char comm[EVENT_NAME_LEN];
    u64 timestamp_ns;
    struct list_head list;
};

static LIST_HEAD(event_list);
static DEFINE_SPINLOCK(event_lock);
static struct timer_list sample_timer;   

static const char *event_type_to_string(enum proc_event_type type){
    if (type == EVENT_FORK) {
        return "FORK";
    } else if (type == EVENT_EXEC) {
        return "EXEC";
    } else if (type == EVENT_EXIT) {
        return "EXIT";
    }

    return "UNKNOWN";
}

static void clear_monitoring_data(void){
    struct proc_event *event;
    struct proc_event *temp;
    unsigned long flags;

    spin_lock_irqsave(&event_lock, flags);

    list_for_each_entry_safe(event, temp, &event_list, list) {
        list_del(&event->list);
        kfree(event);
    }

    stored_events = 0;

    fork_count = 0;
    exec_count = 0;
    exit_count = 0;

    sample_count = 0;
    last_process_count = 0;
    last_total_rss_pages = 0;
    last_total_user_time_ns = 0;
    last_total_system_time_ns = 0;

    spin_unlock_irqrestore(&event_lock, flags);

    pr_info("monitoring data cleared\n");
}

static void add_process_event(enum proc_event_type type, pid_t pid, pid_t ppid, const char *comm){
    struct proc_event *event;
    struct proc_event *oldest_event;
    unsigned long flags;

    event = kmalloc(sizeof(*event), GFP_ATOMIC);

    if (!event) {
        pr_info("failed to allocate memory for event\n");
        return;
    }

    event->type = type;
    event->pid = pid;
    event->ppid = ppid;
    event->timestamp_ns = ktime_get_ns();
    strncpy(event->comm, comm, EVENT_NAME_LEN);
    event->comm[EVENT_NAME_LEN - 1] = '\0';

    spin_lock_irqsave(&event_lock, flags);

    list_add_tail(&event->list, &event_list);
    stored_events++;

    if (type == EVENT_FORK) {
        fork_count++;
    } else if (type == EVENT_EXEC) {
        exec_count++;
    } else if (type == EVENT_EXIT) {
        exit_count++;
    }

    if (stored_events > MAX_EVENTS) {
        oldest_event = list_first_entry(&event_list, struct proc_event, list);
        list_del(&oldest_event->list);
        kfree(oldest_event);
        stored_events--;
    }

    spin_unlock_irqrestore(&event_lock, flags);
}

// trying to capture the actual executable name
static void get_exec_filename(struct pt_regs *regs, char *name_buffer, int size){
    struct pt_regs *syscall_regs;
    const char __user *filename;
    long copied;

    strncpy(name_buffer, current->comm, size);
    name_buffer[size - 1] = '\0';

    syscall_regs = (struct pt_regs *)regs->di;  

    if (!syscall_regs) {
        return;
    }

    filename = (const char __user *)syscall_regs->di;

    if (!filename) {
        return;
    }

    copied = strncpy_from_user(name_buffer, filename, size - 1);

    if (copied < 0) {
        return;
    }

    name_buffer[size - 1] = '\0';
}

static int proc_open(struct inode *inode, struct file *file){
    pr_info("/proc/procmon opened\n");
    return 0;
}

static int proc_release(struct inode *inode, struct file *file){
    pr_info("/proc/procmon closed\n");
    return 0;
}

// read
static ssize_t proc_read(struct file *file, char __user *buffer, size_t len, loff_t *offset){
    char message[SIZE];
    int message_length = 0;
    struct proc_event *event;
    unsigned long flags;
    unsigned long rss_kb;

    if (*offset > 0) {
        return 0;
    }

    rss_kb = last_total_rss_pages * (PAGE_SIZE / 1024);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "procmon status: %s\n",
                                monitoring_enabled ? "enabled" : "disabled");

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "total fork events captured: %ld\n",
                                fork_count);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "total exec events captured: %ld\n",
                                exec_count);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "total exit events captured: %ld\n",
                                exit_count);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "samples taken: %ld\n",
                                sample_count);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "last process count: %d\n",
                                last_process_count);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "last total RSS estimate: %lu KB\n",
                                rss_kb);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "last total user CPU time: %llu ns\n",
                                last_total_user_time_ns);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "last total system CPU time: %llu ns\n",
                                last_total_system_time_ns);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "stored lifecycle events: %d\n",
                                stored_events);

    message_length += scnprintf(message + message_length,
                                SIZE - message_length,
                                "\nRecent lifecycle events:\n");

    spin_lock_irqsave(&event_lock, flags);

    list_for_each_entry(event, &event_list, list) {
        message_length += scnprintf(message + message_length,
                                    SIZE - message_length,
                                    "%s timestamp=%llu pid=%d ppid=%d name=%s\n",
                                    event_type_to_string(event->type),
                                    event->timestamp_ns,
                                    event->pid,
                                    event->ppid,
                                    event->comm);
                          
        if (message_length >= SIZE - 200) {
            break;
        }
    }

    spin_unlock_irqrestore(&event_lock, flags);

    if (copy_to_user(buffer, message, message_length)) {
        return -EFAULT;
    }

    *offset += message_length;
    return message_length;
}

// write
static ssize_t proc_write(struct file *file, const char __user *buffer, size_t len, loff_t *offset){
    char user_input[SIZE];

    if (len >= sizeof(user_input)) {
        return -EINVAL;
    }

    if (copy_from_user(user_input, buffer, len)) {
        return -EFAULT;
    }

    user_input[len] = '\0';

    if (user_input[0] == '0') {
        monitoring_enabled = 0;

    } else if (user_input[0] == '1') {
        monitoring_enabled = 1;

    } else if (user_input[0] == 'c' || user_input[0] == 'C') {
        clear_monitoring_data();

    } else {
        pr_info("invalid input. Use 1, 0, or c\n");
        return -EINVAL;
    }

    return len;
}

static const struct proc_ops proc_fops = {
    .proc_open = proc_open,
    .proc_read = proc_read,
    .proc_write = proc_write,
    .proc_release = proc_release
};

// IOCTL
static long procmon_ioctl(struct file *file, unsigned int cmd, unsigned long arg){
    
    switch (cmd) {
    case PROCMON_IOCTL_ENABLE:
        monitoring_enabled = 1;
        break;

    case PROCMON_IOCTL_DISABLE:
        monitoring_enabled = 0;
        break;

    case PROCMON_IOCTL_CLEAR:
        clear_monitoring_data();
        break;

    default:
        pr_info("invalid ioctl command\n");
        return -EINVAL;
    }

    return 0;
}

static int device_open(struct inode *inode, struct file *file){
    pr_info("/dev/procmonctl opened\n");
    return 0;
}

static int device_release(struct inode *inode, struct file *file){
    pr_info("/dev/procmonctl closed\n");
    return 0;
}

static const struct file_operations device_fops = {
    .owner = THIS_MODULE,
    .open = device_open,
    .release = device_release,
    .unlocked_ioctl = procmon_ioctl
};

static struct miscdevice procmon_device = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = DEVICE_NAME,
    .fops = &device_fops
};

static void sample_timer_callback(struct timer_list *t){
    struct task_struct *task;   
    struct mm_struct *mm;       
    int process_count = 0;
    unsigned long total_rss_pages = 0;
    u64 total_user_time_ns = 0;
    u64 total_system_time_ns = 0;
    u64 user_time;
    u64 system_time;
    unsigned long flags;

    if (monitoring_enabled) {
        for_each_process(task) {
            process_count++;

            mm = get_task_mm(task);

            if (mm) {
                total_rss_pages += get_mm_rss(mm);
                mmput(mm);
            }

            task_cputime_adjusted(task, &user_time, &system_time);
            total_user_time_ns += user_time;
            total_system_time_ns += system_time;
        }

        spin_lock_irqsave(&event_lock, flags);

        sample_count++;
        last_process_count = process_count;
        last_total_rss_pages = total_rss_pages;
        last_total_user_time_ns = total_user_time_ns;
        last_total_system_time_ns = total_system_time_ns;

        spin_unlock_irqrestore(&event_lock, flags);

        pr_info("procmon: sample taken processes=%d rss=%lu KB user=%llu ns system=%llu ns\n",
                process_count,
                total_rss_pages * (PAGE_SIZE / 1024),
                total_user_time_ns,
                total_system_time_ns);
    }

    mod_timer(&sample_timer, jiffies + msecs_to_jiffies(SAMPLE_INTERVAL_MS));
}

static int fork_handler(struct kretprobe_instance *ri, struct pt_regs *regs){
    long child_pid;

    if (!monitoring_enabled) {
        return 0;
    }

    child_pid = regs_return_value(regs);

    if (child_pid <= 0) {
        return 0;
    }

    add_process_event(EVENT_FORK, child_pid, current->pid, current->comm);

    pr_info("procmon: fork detected parent=%d child=%ld parent_name=%s\n",
            current->pid,
            child_pid,
            current->comm);

    return 0;
}

static struct kretprobe fork_probe = {
    .kp.symbol_name = "kernel_clone",
    .handler = fork_handler,
    .maxactive = 20,  
};

static int exec_handler(struct kprobe *p, struct pt_regs *regs){
    char exec_name[EVENT_NAME_LEN];

    if (!monitoring_enabled) {
        return 0;
    }

    get_exec_filename(regs, exec_name, EVENT_NAME_LEN);

    add_process_event(EVENT_EXEC,
                      current->pid,
                      current->real_parent ? current->real_parent->pid : 0,
                      exec_name);

    pr_info("procmon: exec detected PID=%d name=%s\n",
            current->pid,
            exec_name);

    return 0;
}
                                                                      
static struct kprobe exec_probe = {
    .symbol_name = "__x64_sys_execve",
    .pre_handler = exec_handler,
};

static int exit_handler(struct kprobe *p, struct pt_regs *regs){
    if (!monitoring_enabled) {
        return 0;
    }

    add_process_event(EVENT_EXIT,
                      current->pid,
                      current->real_parent ? current->real_parent->pid : 0,
                      current->comm);

    pr_info("procmon: exit detected PID=%d name=%s\n",
            current->pid,
            current->comm);

    return 0;
}

static struct kprobe exit_probe = {
    .symbol_name = "do_exit",       
    .pre_handler = exit_handler,
};

static int __init start_program(void){
    int ret;

    proc_entry = proc_create(PROC_NAME, 0666, NULL, &proc_fops);

    if (!proc_entry) {
        pr_err("failed to create /proc/%s\n", PROC_NAME);
        return -ENOMEM;
    }

    ret = misc_register(&procmon_device);

    if (ret) {
        pr_err("failed to register /dev/%s\n", DEVICE_NAME);
        proc_remove(proc_entry);
        return ret;
    }

    ret = register_kretprobe(&fork_probe);

    if (ret < 0) {
        pr_err("failed to register fork probe, error=%d\n", ret);
        misc_deregister(&procmon_device);
        proc_remove(proc_entry);
        return ret;
    }

    ret = register_kprobe(&exec_probe);

    if (ret < 0) {
        pr_err("failed to register exec probe, error=%d\n", ret);
        unregister_kretprobe(&fork_probe);
        misc_deregister(&procmon_device);
        proc_remove(proc_entry);
        return ret;
    }

    ret = register_kprobe(&exit_probe);

    if (ret < 0) {
        pr_err("failed to register exit probe, error=%d\n", ret);
        unregister_kprobe(&exec_probe);
        unregister_kretprobe(&fork_probe);
        misc_deregister(&procmon_device);
        proc_remove(proc_entry);
        return ret;
    }

    timer_setup(&sample_timer, sample_timer_callback, 0);
    mod_timer(&sample_timer, jiffies + msecs_to_jiffies(SAMPLE_INTERVAL_MS));

    pr_info("kernel module loaded\n");
    pr_info("proc/%s created\n", PROC_NAME);
    pr_info("/dev/%s created\n", DEVICE_NAME);
    pr_info("probes registered\n");

    return 0;
}

static void __exit end_program(void){
    monitoring_enabled = 0;

    timer_delete_sync(&sample_timer);
    pr_info("sampling timer stopped\n");

    unregister_kprobe(&exit_probe);
    unregister_kprobe(&exec_probe);
    unregister_kretprobe(&fork_probe);
    pr_info("probes unregistered\n");

    clear_monitoring_data();

    misc_deregister(&procmon_device);
    pr_info("/dev/%s removed\n", DEVICE_NAME);

    proc_remove(proc_entry);
    pr_info("/proc/%s removed\n", PROC_NAME);
    pr_info("kernel module unloaded\n");
}

MODULE_AUTHOR("THUBELIHLE JOEL MASILELA");
MODULE_DESCRIPTION("Lightweight Kernel-Level Process Monitoring Prototype");
MODULE_LICENSE("GPL");

module_init(start_program);
module_exit(end_program);