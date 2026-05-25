// SPDX-License-Identifier: GPL-2.0
/*
 * wordlog.c
 *
 * Features:
 *  - procfs interface for userspace text input/output (/proc/wordlog)
 *  - Internal linked list of individual words
 *  - Mutex protection for concurrent access
 *  - Periodic workqueue + timer: logs one word per second to kernel log
 *
 * Usage:
 *   echo "Writing some words to word log..." > /proc/wordlog	# write words
 *   cat /proc/wordlog											# read all stored words
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/string.h>

#define MODULE_NAME     "wordlog"
#define PROC_ENTRY_NAME "wordlog"
#define MAX_INPUT_SIZE  4096

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Ian Dannapel");
MODULE_DESCRIPTION("Stores text from userspace, logs one word/sec via workqueue");
MODULE_VERSION("1.0");

/* -----------------------------------------------------------------------
 * Data structures
 * --------------------------------------------------------------------- */

/**
 * struct word_entry - node in the internal linked list
 * @list:  kernel list_head for intrusive list
 * @text:  dynamically allocated copy of a single word
 */
struct word_entry {
	struct list_head list;
	char *text;
};

/* Head of the doubly-linked list of word entries */
static LIST_HEAD(word_list);

/*
 * current_entry: pointer to the word node currently being logged.
 *                NULL means the list is empty or not yet started.
 * parked:        true after the last word has been logged once.
 *                Reset to false when a new word is appended, so the
 *                timer resumes from the next new entry automatically.
 */
static struct word_entry *current_entry = NULL;
static bool               parked        = false;

/* Mutex protecting word_list, current_entry, and parked */
static DEFINE_MUTEX(text_mutex);

/* -----------------------------------------------------------------------
 * Word-logging via workqueue + timer
 * --------------------------------------------------------------------- */

static struct workqueue_struct *wq;
static struct work_struct       log_work;
static struct timer_list        word_timer;

/**
 * log_next_word_work - work handler: log current word, advance cursor.
 *
 * Parks after the last word is logged. Resumes automatically when a new
 * word is appended via /proc/wordlog (parked is reset by the write path).
 */
static void log_next_word_work(struct work_struct *work)
{
	mutex_lock(&text_mutex);

	if (list_empty(&word_list) || parked)
		goto out;

	/* Initialise cursor on very first call after a write */
	if (!current_entry)
		current_entry = list_first_entry(&word_list,
						  struct word_entry, list);

	pr_info("[%s] word: \"%s\"\n", MODULE_NAME, current_entry->text);

	if (list_is_last(&current_entry->list, &word_list)) {
		/* Last word just logged – park until new words arrive */
		parked = true;
	} else {
		current_entry = list_next_entry(current_entry, list);
	}

out:
	mutex_unlock(&text_mutex);
}

/**
 * word_timer_callback - fires every second, schedules the work item.
 */
static void word_timer_callback(struct timer_list *t)
{
	queue_work(wq, &log_work);
	mod_timer(&word_timer, jiffies + HZ);
}

/* -----------------------------------------------------------------------
 * procfs interface
 * --------------------------------------------------------------------- */

/**
 * wordlog_seq_show - called by seq_file to fill the read buffer.
 * Iterates the list and outputs every stored word.
 */
static int wordlog_seq_show(struct seq_file *m, void *v)
{
	struct word_entry *entry;

	mutex_lock(&text_mutex);
	if (list_empty(&word_list)) {
		seq_printf(m, "(no entries)\n");
	} else {
		list_for_each_entry(entry, &word_list, list)
			seq_printf(m, "%s\n", entry->text);
	}
	mutex_unlock(&text_mutex);
	return 0;
}

static int wordlog_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, wordlog_seq_show, NULL);
}

/**
 * wordlog_proc_write - receive text from userspace, split into words,
 *                      append each as a separate node to word_list.
 */
static ssize_t wordlog_proc_write(struct file *file,
				  const char __user *ubuf,
				  size_t count, loff_t *ppos)
{
	struct word_entry *entry;
	char   *kbuf, *p, *token;
	size_t  len;

	if (count == 0)
		return 0;

	len  = min(count, (size_t)MAX_INPUT_SIZE);
	kbuf = kmalloc(len + 1, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	if (copy_from_user(kbuf, ubuf, len)) {
		kfree(kbuf);
		return -EFAULT;
	}
	kbuf[len] = '\0';

	/* Strip trailing newline added by shell echo */
	if (len > 0 && kbuf[len - 1] == '\n')
		kbuf[len - 1] = '\0';

	/* Split into words and append each to the list */
	p = kbuf;
	while ((token = strsep(&p, " \t\n")) != NULL) {
		if (*token == '\0')
			continue;   /* skip consecutive delimiters */

		entry = kmalloc(sizeof(*entry), GFP_KERNEL);
		if (!entry)
			break;

		entry->text = kstrdup(token, GFP_KERNEL);
		if (!entry->text) {
			kfree(entry);
			break;
		}
		INIT_LIST_HEAD(&entry->list);

		mutex_lock(&text_mutex);
		list_add_tail(&entry->list, &word_list);
		/* New word appended – unpark the timer if it was waiting */
		parked = false;
		mutex_unlock(&text_mutex);

		pr_info("[%s] stored: \"%s\"\n", MODULE_NAME, entry->text);
	}

	kfree(kbuf);
	return count;
}

/* procfs file operations */
static const struct proc_ops wordlog_proc_ops = {
	.proc_open    = wordlog_proc_open,
	.proc_read    = seq_read,
	.proc_write   = wordlog_proc_write,
	.proc_lseek   = seq_lseek,
	.proc_release = single_release,
};

/* -----------------------------------------------------------------------
 * Module init / exit
 * --------------------------------------------------------------------- */

static int __init wordlog_init(void)
{
	struct proc_dir_entry *pde;

	/* Create /proc/wordlog */
	pde = proc_create(PROC_ENTRY_NAME, 0666, NULL, &wordlog_proc_ops);
	if (!pde) {
		pr_err("[%s] failed to create /proc/%s\n",
		       MODULE_NAME, PROC_ENTRY_NAME);
		return -ENOMEM;
	}

	/* Set up a dedicated single-threaded workqueue */
	wq = create_singlethread_workqueue(MODULE_NAME "_wq");
	if (!wq) {
		proc_remove(pde);
		return -ENOMEM;
	}
	INIT_WORK(&log_work, log_next_word_work);

	/* Arm a repeating one-second timer */
	timer_setup(&word_timer, word_timer_callback, 0);
	mod_timer(&word_timer, jiffies + HZ);

	pr_info("[%s] module loaded – /proc/%s ready\n",
		MODULE_NAME, PROC_ENTRY_NAME);
	return 0;
}

static void __exit wordlog_exit(void)
{
	struct word_entry *entry, *tmp;

	del_timer_sync(&word_timer);
	flush_workqueue(wq);
	destroy_workqueue(wq);

	remove_proc_entry(PROC_ENTRY_NAME, NULL);

	mutex_lock(&text_mutex);
	current_entry = NULL;
	parked        = false;
	list_for_each_entry_safe(entry, tmp, &word_list, list) {
		list_del(&entry->list);
		kfree(entry->text);
		kfree(entry);
	}
	mutex_unlock(&text_mutex);

	pr_info("[%s] module unloaded\n", MODULE_NAME);
}

module_init(wordlog_init);
module_exit(wordlog_exit);
