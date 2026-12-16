#include <proc/sched.h>
#include <proc/binfmt.h>
#include <proc/ptrace.h>
#include <proc/elf.h>
#include <x86/ldt.h>
#include <x86/uaccess.h>
#include <x86/fpu.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>

#define MAX_ARG_STRLEN			(16 * PAGE_SIZE)
#define MAX_ARG_TOTAL			(24 * PAGE_SIZE)

/* binary formats */
static LIST_HEAD(formats);

/*
 * Copy strings to binary program structure.
 */
void copy_strings(struct binprm *bprm, int argc, char **argv)
{
	char *str, *p = bprm->p;
	int i;

	/* copy argv */
	for (i = 0; i < argc; i++) {
		str = argv[i];
		while (*str)
			*p++ = *str++;
		*p++ = 0;
	}

	/* update program position */
	bprm->p = p;
}

/*
 * Count user strings and their total length.
 */
static int count_user_strings(char *const argv[], int *count, int *len)
{
	const char *str;
	long n;
	int i;

	*count = *len = 0;
	if (!argv)
		return 0;

	for (i = 0;; i++) {
		/* get string pointer */
		if (get_user(str, &argv[i]))
			return -EFAULT;
		if (!str)
			break;

		/* get string length */
		n = strnlen_user(str, MAX_ARG_STRLEN);
		if (!n)
			return -EFAULT;

		/* check length */
		if (n > MAX_ARG_STRLEN || *len + n > MAX_ARG_TOTAL)
			return -E2BIG;

		*len += n;
	}

	*count = i;
	return 0;
}

/*
 * Copy using strings to binary program struct.
 */
static int copy_user_strings(struct binprm *bprm, int argc, char *const argv[], size_t room)
{
	const char *str;
	long n;
	int i;

	for (i = 0; i < argc; i++) {
		/* get string pointer */
		if (get_user(str, &argv[i]) || !str)
			return -EFAULT;

		/* copy string */
		n = strncpy_from_user(bprm->p, str, room);
		if (n < 0)
			return -EFAULT;
		if ((size_t) n >= room)
			return -E2BIG;

		bprm->p += n + 1;
		room -= n + 1;
	}

	return 0;
}

/*
 * Open a dentry.
 */
int open_dentry(struct dentry *dentry, mode_t mode)
{
	struct inode *inode = dentry->d_inode;
	struct file *filp;
	int fd, ret;

	/* check inode */
	ret = -EINVAL;
	if (!inode->i_op || !inode->i_op->fops)
		goto out;

	/* get a file */
	ret = -ENFILE;
	filp = get_empty_filp();
	if (!filp)
		goto out;

	/* set file */
	filp->f_flags = mode;
	filp->f_mode = (mode + 1) & O_ACCMODE;
	filp->f_dentry = dget(dentry);
	filp->f_pos = 0;
	filp->f_op = inode->i_op->fops;

	/* open file */
	if (filp->f_op->open) {
		ret = filp->f_op->open(inode, filp);
		if (ret)
			goto out_fput;
	}

	/* get a file slot */
	fd = ret = get_unused_fd();
	if (ret < 0)
		goto out_fput;

	/* install file */
	current->files->filp[fd] = filp;
	return fd;
out_fput:
	fput(filp);
out:
	return ret;
}

/*
 * Read a dentry.
 */
int read_exec(struct dentry *dentry, off_t offset, char *addr, size_t count)
{
	struct inode *inode = dentry->d_inode;
	int ret = -ENOEXEC;
	struct file file;

	/* check inode */
	if (!inode->i_op || !inode->i_op->fops)
		goto out;

	/* set a private file */
	if (init_private_file(&file, dentry, 1))
		goto out;
	if (!file.f_op->read)
		goto out_release;

	/* seek to position */
	if (file.f_op->llseek) {
		if (file.f_op->llseek(&file, offset, 0) != offset)
 			goto out_release;
	} else {
		file.f_pos = offset;
	}

	/* read */
	ret = file.f_op->read(&file, addr, count, &file.f_pos);
out_release:
	if (file.f_op->release)
		file.f_op->release(inode, &file);
out:
	return ret;
}

/*
 * Prepare a binary program.
 */
int prepare_binprm(struct binprm *bprm)
{
	struct inode *inode = bprm->dentry->d_inode;
	int mode = inode->i_mode;
	int ret;

	/* muse be a regular file */
	if (!S_ISREG(mode))
		return -EACCES;

	/* with at least one execute bit set */
	if (!(mode & 0111))
		return -EACCES;

	/* filesystem must not be mounted noexec */
	if (IS_NOEXEC(inode))
		return -EACCES;
	if (!inode->i_sb)
		return -EACCES;

	/* check permissions */
	ret = permission(inode, MAY_EXEC);
	if (ret)
		return ret;

	/* uid/gid */
	bprm->e_uid = current->euid;
	bprm->e_gid = current->egid;
	bprm->priv_change = 0;

	/* set uid ? */
	if (mode & S_ISUID) {
		bprm->e_uid = inode->i_uid;
		if (bprm->e_uid != current->euid)
			bprm->priv_change = 1;
	}

	/* set gid ? */
	if ((mode & (S_ISGID | S_IXGRP)) == (S_ISGID | S_IXGRP)) {
		bprm->e_gid = inode->i_gid;
		if (!task_in_group(current, bprm->e_gid))
			bprm->priv_change = 1;
	}

	/* check permissions */
	if (bprm->priv_change) {
		current->dumpable = 0;

		if (IS_NOSUID(inode)
			|| (current->ptrace & PT_PTRACED)
			|| current->fs->count > 1
			|| current->sig->count > 1
			|| current->files->count > 1)
			return -EPERM;
	}

	/* read header */
	memset(bprm->buf, 0, sizeof(bprm->buf));
	return read_exec(bprm->dentry, 0, bprm->buf, 128);
}

/*
 * Make signals private.
 */
static int make_private_signals()
{
	struct signal_struct *sig_new;

	if (current->sig->count <= 1)
		return 0;

	/* allocate a private sig */
	sig_new = (struct signal_struct *) kmalloc(sizeof(struct signal_struct));
	if (!sig_new)
		return -ENOMEM;

	/* copy actions */
	sig_new->count = 1;
	memcpy(sig_new->action, current->sig->action, sizeof(sig_new->action));
	current->sig = sig_new;

	return 0;
}

/*
 * Release old signals.
 */
static void release_old_signals(struct signal_struct *sig_old)
{
	if (current->sig == sig_old)
		return;

	sig_old->count--;
}

/*
 * Flust signal handlers.
 */
static void flush_signal_handlers()
{
	int i;

	for (i = 0; i < _NSIG; i++) {
		if (current->sig->action[i].sa_handler != SIG_IGN)
			current->sig->action[i].sa_handler = SIG_DFL;

		current->sig->action[i].sa_flags = 0;
		sigemptyset(&current->sig->action[i].sa_mask);
	}

	/* no alternate signal stack in the new program */
	current->sas_ss_sp = 0;
	current->sas_ss_size = 0;
}

/*
 * Flush old files.
 */
static void flush_old_files()
{
	int fd;

	for (fd = 0; fd < NR_OPEN; fd++) {
		if (FD_ISSET(fd, &current->files->close_on_exec)) {
			sys_close(fd);
			FD_CLR(fd, &current->files->close_on_exec);
		}
	}
}

/*
 * Flush memory regions.
 */
static int exec_mmap()
{
	struct mm_struct *mm_new, *mm_old;
	int ret;

	/* clear all memory regions */
	if (current->mm->count == 1) {
		task_release_mmap(current);
		task_exit_mmap(current->mm);
		return 0;
	}

	/* allocate a new mm struct */
	mm_new = task_alloc_mm();
	if (!mm_new)
		return -ENOMEM;

	/* copy segments */
	ret = clone_ldt(current->mm, mm_new);
	if (ret)
		goto err;

	/* create a new page directory */
	ret = -ENOMEM;
	mm_new->pgd = create_page_directory();
	if (!mm_new->pgd)
		goto err;

	/* set new mm struct */
	mm_old = current->mm;
	current->mm = mm_new;

	/* switch to new page directory */
	switch_pgd(current->mm->pgd);

	/* release mapping */
	task_release_mmap(current);
	mmput(mm_old);

	return 0;
err:
	if (mm_new->ldt)
		kfree(mm_new->ldt);
	kfree(mm_new);
	return ret;
}

/*
 * Clear current executable (clear memory, signals and files).
 */
int flush_old_exec(struct binprm *bprm)
{
	struct signal_struct *sig_old = current->sig;
	int ret;

	/* make sig private */
	ret = make_private_signals();
	if (ret)
		goto err_sig;

	/* clear all memory regions */
	ret = exec_mmap();
	if (ret)
		goto err_mm;

	/* release old signals */
	release_old_signals(sig_old);

	/* dumpable ? */
	bprm->dumpable = 0;
	if (current->euid == current->uid && current->egid == current->gid)
		bprm->dumpable = !bprm->priv_change;
	else
		current->dumpable = 0;

	if (bprm->e_uid != current->euid || bprm->e_gid != current->egid || permission(bprm->dentry->d_inode, MAY_READ)) {
		bprm->dumpable = 0;
		current->dumpable = 0;
	}

	/* flush signal handlers and files */
	flush_signal_handlers();
	flush_old_files();

	return 0;
err_mm:
	if (current->sig != sig_old)
		kfree(current->sig);
err_sig:
	current->sig = sig_old;
	return ret;
}

/*
 * Compute credentials.
 */
void compute_creds(struct binprm *bprm)
{
	current->suid = bprm->e_uid;
	current->euid = bprm->e_uid;
	current->fsuid = bprm->e_uid;
	current->sgid = bprm->e_gid;
	current->egid = bprm->e_gid;
	current->fsgid = bprm->e_gid;

	if (current->euid != current->uid || current->egid != current->gid) {
		bprm->dumpable = 0;
		current->dumpable = 0;
	}
}

/*
 * Load a binary file.
 */
int search_binary_handler(struct binprm *bprm)
{
	struct list_head *pos;
	struct binfmt *fmt;
	int ret = -ENOEXEC;

	/* find binary format */
	list_for_each(pos, &formats) {
		fmt = list_entry(pos, struct binfmt, list);

		/* load binary */
		ret = fmt->load_binary(bprm);

		/* handle success */
		if (ret >= 0)
			return ret;

		/* handle fatal error */
		if (ret != -ENOEXEC || !bprm->dentry)
			return ret;
	}

	return ret;
}

/*
 * Execve system call.
 */
long sys_execve(const char *upath, char *const argv[], char *const envp[])
{
	struct dentry *dentry;
	int ret, was_dumpable;
	struct binprm bprm;
	char *kpath;

	/* copy path from user space */
	kpath = getname(upath);
	if (IS_ERR(kpath))
		return PTR_ERR(kpath);

	/* resolve path */
	dentry = open_namei(AT_FDCWD, kpath, 0, 0);
	if (IS_ERR(dentry)) {
		putname(kpath);
		return PTR_ERR(dentry);
	}

	/* reset barg */
	memset(&bprm, 0, sizeof(struct binprm));
	bprm.filename = kpath;
	bprm.dentry = dentry;
	was_dumpable = current->dumpable;
	current->dumpable = 0;

	/* prepare binary program */
	ret = prepare_binprm(&bprm);
	if (ret < 0)
		goto out;

	/* get argc */
	ret = count_user_strings(argv, &bprm.argc, &bprm.argv_len);
	if (ret)
		goto out;

	/* get envc */
	ret = count_user_strings(envp, &bprm.envc, &bprm.envp_len);
	if (ret)
		goto out;

	/* allocate buffer */
	bprm.buf_args = bprm.p = (char *) kmalloc(bprm.argv_len + bprm.envp_len);
	if (!bprm.buf_args) {
		ret = -ENOMEM;
		goto out;
	}

	/* copy argv/envp to binary program structure */
	ret = copy_user_strings(&bprm, bprm.argc, argv, bprm.argv_len);
	if (ret)
		goto out;
	ret = copy_user_strings(&bprm, bprm.envc, envp, bprm.envp_len);
	if (ret)
		goto out;

	/* load binary */
	ret = search_binary_handler(&bprm);

	/* handle success */
	if (ret >= 0) {
		fpu_reset();
		current->dumpable = bprm.dumpable;
		dput(bprm.dentry);
		putname(kpath);
		return ret;
	}
out:
	/* on error, clean binary program */
	if (bprm.dentry)
		dput(bprm.dentry);
	kfree(bprm.buf_args);
	putname(kpath);
	current->dumpable = was_dumpable;
	return ret;
}

/*
 * Register a binary format.
 */
int register_binfmt(struct binfmt *fmt)
{
	struct list_head *pos;
	struct binfmt *tmp;

	/* check binary format */
	if (!fmt)
		return -EINVAL;

	/* check if this binary format is already registered */
	list_for_each(pos, &formats) {
		tmp = list_entry(pos, struct binfmt, list);
		if (fmt == tmp)
			return -EBUSY;
	}

	/* register binary format */
	list_add(&fmt->list, &formats);

	return 0;
}

/*
 * Init binary formats.
 */
void init_binfmt()
{
	init_elf_binfmt();
	init_script_binfmt();
}
