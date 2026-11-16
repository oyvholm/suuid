/*
 * tests.c
 * File ID: ee49f58e-9f61-11e6-b9e0-e6436a218c69
 *
 * (C)opyleft 2016- Øyvind A. Holm <sunny@sunbase.org>
 *
 * This program is free software; you can redistribute it and/or modify it 
 * under the terms of the GNU General Public License as published by the Free 
 * Software Foundation; either version 2 of the License, or (at your option) 
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT 
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or 
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for 
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with 
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "suuid.h"

#define TYPE_HELP_STR  EXECSTR ": Type \"" EXECSTR " --help\" for help" \
                       " screen. Returning with value 1.\n"
#define OPTION_ERROR_STR  EXECSTR ": Option error\n" TYPE_HELP_STR

/* 2025-04-26T21:02:32.1107790Z */
#define R_TIMESTAMP  "2[0-9]{3}-[01][0-9]-[0-3][0-9]" \
                     "T" \
                     "[0-2][0-9]:[0-5][0-9]:[0-6][0-9]\\.[0-9]{7}" \
                     "Z"

/* c5450b4e-22e1-11f0-bffd-83850402c3ce */
#define R_UUID  "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"

#define HNAME  "hname"

#define delete_logfile()  delete_logfile_func(__FILE__, __LINE__)
#define init_tempdir()  init_tempdir_func(__FILE__, __LINE__)
#define set_env(name, val)  set_env_func(__FILE__, __LINE__, (name), (val))
#define uc(cmd, num_stdout, num_stderr, ...)  \
        uc_func(__FILE__, __LINE__, (cmd), (num_stdout), (num_stderr), \
                __VA_ARGS__)
#define unset_env(a)  unset_env_func(__FILE__, __LINE__, (a))
#define verify_logfile(entry, uuid_count, ...)  \
        verify_logfile_func(__FILE__, __LINE__, (entry), (uuid_count), \
                            __VA_ARGS__)

/* Used in chk_unique_macs() */
enum cum_mode {
	CHECK_UNIQUE,
	CHECK_EQUAL
};

/* Used in chk_rr_im() to specify which stderr output is expected. */
enum rr_msgs {
	RR_ILLEGAL_CHARS,
	RR_MULTICAST,
	RR_WRONG_LENGTH
};

static char *logfile;
static const char *rcfile = LST_TMPDIR "/" STD_RCFILE;

/******************************************************************************
                             --selftest functions
******************************************************************************/

/*
 * set_env_func() - Sets the environment variable `name` to `val`. It's 
 * normally not meant to be called directly, but via the set_env() macro that 
 * takes care of specifying `__LINE__` automatically.
 *
 * Returns 1 if unsetenv() failed, otherwise it returns 0.
 */

static int set_env_func(const char *file, const int linenum, const char *name,
                        const char *val)
{
	assert(name);
	assert(*name);
	assert(val);

	if (OK_SUCCESS_L(setenv(name, val, 1), file, linenum,
	                 "Set %s=\"%s\"", name, val)) {
		diag_errno(); /* gncov */
		return 1; /* gncov */
	}

	return 0;
}

/*
 * unset_env_func() - Unsets the environment variable `name` and prefixes the 
 * test description with `funcname` and `linenum` to avoid duplicated test 
 * descriptions. It's normally not meant to be called directly, but via the 
 * unset_env() macro that takes care of specifying `__LINE__` automatically.
 *
 * Returns 1 if unsetenv() failed, otherwise it returns 0.
 */

static int unset_env_func(const char *file, const int linenum,
                          const char *name)
{
	assert(name);
	assert(*name);

	if (!OK_SUCCESS_L(unsetenv(name), file, linenum, "Delete the %s envvar",
                                                   name))
		return 0;

	lst_diag("Cannot delete %s: %s", name, strerror(errno)); /* gncov */
	errno = 0; /* gncov */

	return 1; /* gncov */
}

/*
 * bb_allocstr() - binbuf version of lst_allocstr(), i.e., stores a binbuf 
 * string in `dest` by providing printf()-like arguments. Returns `dest->buf`, 
 * or NULL if allocation failed.
 */

static char *bb_allocstr(struct lst_binbuf *dest, const char *format, ...)
{
	va_list ap;
	char *p;

	assert(dest);
	assert(format);

	va_start(ap, format);
	p = lst_allocstr_va(format, ap);
	va_end(ap);
	if (!p)
		return NULL; /* gncov */
	dest->buf = p;
	dest->len = strlen(dest->buf);
	dest->alloc = dest->len + 1;

	return dest->buf;
}

/*
 * create_file() - Create file `file` and write the string `txt` to it. If any 
 * error occurred, NULL is returned. Otherwise, it returns `txt`. If `txt` is 
 * NULL, an empty file is created and an empty string is returned.
 */

static const char *create_file(const char *file, const char *txt)
{
	const char *retval = NULL;
	FILE *fp = NULL;

	assert(file);
	assert(*file);

	fp = fopen(file, "w");
	if (!fp)
		return NULL;
	if (txt) {
		int i;

		i = fputs(txt, fp);
		if (i == EOF)
			goto out; /* gncov */
		retval = txt;
	} else {
		retval = "";
	}

out:
	fclose(fp);

	return retval;
}

/*
 * print_version_info() - Displays output from the --version command. Returns 0 
 * if ok, or 1 if lst_streams_exec() failed.
 */

static int print_version_info(void)
{
	struct lst_streams ss;
	int res;

	lst_streams_init(&ss);
	res = lst_streams_exec(&ss, chp{ lst_execname, "--version", NULL });
	if (res) {
		failed_ok("lst_streams_exec()"); /* gncov */
		if (ss.err.buf) /* gncov */
			lst_diag(ss.err.buf); /* gncov */
		return 1; /* gncov */
	}
	lst_diag("========== BEGIN version info ==========\n"
	         "%s"
	         "=========== END version info ===========",
	         no_null(ss.out.buf));
	lst_streams_free(&ss);

	return 0;
}

/******************************************************************************
                       suuid-specific selftest functions
******************************************************************************/

/*
 * init_testvars() - Initializes file-static variables and environment 
 * variables to use the temporary directory defined in LST_TMPDIR. Returns 1 if 
 * anything fails, or 0 if OK.
 */

static int init_testvars(void)
{
	char *cwd = NULL;
	int retval = 1;
	struct Rc rc;

	lst_diag("Initialize variables and the environment");

	lst_init_home();
	cwd = getpath();
	if (!cwd) {
		failed_ok("getpath()"); /* gncov */
		return 1; /* gncov */
	}

	if (unset_env(ENV_EDITOR))
		goto cleanup; /* gncov */
	if (unset_env(ENV_HOSTNAME))
		goto cleanup; /* gncov */
	if (unset_env(ENV_LOGDIR))
		goto cleanup; /* gncov */
	if (unset_env(ENV_SESS))
		goto cleanup; /* gncov */

	init_rc(&rc);
	rc.hostname = HNAME;
	logfile = lst_allocstr("%s/%s/%s/%s%s",
	                       cwd, LST_TMPDIR, LOGDIR_NAME, get_hostname(&rc),
	                       LOGFILE_EXTENSION);
	if (!logfile) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	retval = 0;

cleanup:
	free(cwd);

	return retval;
}

/*
 * count_uuids() - Returns the number of UUIDs followed by separator `sep` in 
 * the string `buf`. If an invalid UUID or separator is found, it returns the 
 * number of valid UUIDs and separators up until then.
 */

static unsigned long count_uuids(const char *buf, const char *sep)
{
	const char *p = buf, *endbuf;
	unsigned long count = 0L;
	size_t sep_len, both_len;

	assert(buf);
	assert(sep);

	sep_len = strlen(sep);
	both_len = UUID_LENGTH + sep_len;
	endbuf = p + strlen(buf);
	if ((size_t)(endbuf - p) < both_len)
		goto out;

	while ((size_t)(endbuf - p) >= both_len) {
		if (!valid_uuid(p, false))
			goto out;
		p += UUID_LENGTH;
		if (strncmp(p, sep, sep_len))
			goto out;
		p += sep_len;
		count++;
	}

out:
	return count;
}

/*
 * uc_check_va() - Verifies that `output` contains `num_exp` number of UUIDs. 
 * `name` describes if it's stdout or stderr, and the value there can be "out" 
 * or "err". `desc` is a short test description, and `ap` is printf-like 
 * arguments as a va_list. `linenum` is `__LINE__` from the caller function.
 */

static void uc_check_va(const char *file, const int linenum, const char *name,
                        const char *output, const unsigned long num_exp,
                        const char *desc, va_list ap)
{
	va_list ap_copy;
	char *desc_str = NULL;
	size_t buflen;
	unsigned long found;

	assert(name);
	assert(strlen(name) == 3);
	assert(output);
	assert(desc);
	assert(*desc);

	buflen = strlen(desc) + strlen(" (stdXXX)") + 1;
	desc_str = malloc(buflen);
	if (!desc_str) {
		failed_ok("malloc()"); /* gncov */
		return; /* gncov */
	}
	snprintf(desc_str, buflen, "%s (std%s)", desc, name);

	found = count_uuids(output, "\n");
	va_copy(ap_copy, ap);
	lst_ok_va(!(found == num_exp), file, linenum, desc_str, ap_copy);
	if (found != num_exp) {
		lst_diag("std%s: Found %lu UUID%s, expected %lu", /* gncov */
		         name, found, found == 1 ? "" : "s", num_exp);
		lst_diag("%s(): std%s = \"%s\"", /* gncov */
		         __func__, name, output);
	}

	va_end(ap_copy);
	free(desc_str);
}

/*
 * uc_check() - Frontend against uc_check_va(). Read the description of that 
 * function for more info.
 */

static void uc_check(const char *file, const int linenum, const char *name,
                     const char *output, const unsigned long num_exp,
                     const char *desc, ...)
{
	va_list ap;

	assert(name);
	assert(strlen(name) == 3);
	assert(output);
	assert(desc);
	assert(*desc);

	va_start(ap, desc);
	uc_check_va(file, linenum, name, output, num_exp, desc, ap);
	va_end(ap);
}

/*
 * uc_func() - Executes command `cmd` and verifies that stdout and stderr 
 * contains the correct number of uuids. `desc` is a description of the test. 
 * Not meant to be called directly, but via the uc() macro that logs the line 
 * number automatically. Returns nothing.
 */

static void uc_func(const char *file, const int linenum, char *cmd[],
                    const unsigned long num_stdout,
                    const unsigned long num_stderr, const char *desc, ...)
{
	struct lst_streams ss;
	va_list ap;
	char *s;

	assert(cmd);
	assert(*cmd);
	if (!cmd) {
		OK_ERROR("%s(): cmd is NULL", __func__); /* gncov */
		return; /* gncov */
	}
	assert(desc);
	assert(*desc);

	lst_streams_init(&ss);
	lst_streams_exec(&ss, cmd);

	va_start(ap, desc);
	uc_check_va(file, linenum, "out", ss.out.buf, num_stdout, desc, ap);
	uc_check_va(file, linenum, "err", ss.err.buf, num_stderr, desc, ap);
	s = lst_allocstr_va(desc, ap);
	if (s) {
		OK_EQUAL_L(ss.ret, EXIT_SUCCESS, file, linenum,
		           "%s (retval)", s);
		print_gotexp_int(ss.ret, EXIT_SUCCESS);
	} else {
		failed_ok("lst_allocstr_va()"); /* gncov */
	}
	free(s);
	va_end(ap);

	lst_streams_free(&ss);
}

/*
 * hostname_logfile() - Returns an allocated string to the log file when HNAME 
 * isn't used, i.e., when the value from get_hostname() is used. `dir` is the 
 * name of the log directory. If `dir` is NULL, the default name defined in 
 * LOGDIR_NAME is used. Returns NULL on error.
 */

static char *hostname_logfile(const char *dir)
{
	struct Rc rc;
	char *hostname, *hostname_log;

	init_rc(&rc);
	hostname = get_hostname(&rc);
	if (!hostname) {
		failed_ok("get_hostname()"); /* gncov */
		return NULL; /* gncov */
	}
	hostname_log = lst_allocstr("%s/%s/%s%s",
	                            LST_TMPDIR, dir ? dir : LOGDIR_NAME,
	                            hostname, LOGFILE_EXTENSION);
	if (!hostname_log)
		failed_ok("lst_allocstr()"); /* gncov */

	return hostname_log;
}

/*
 * delete_logfile_func() - Deletes the log file. For the `funcname` value, 
 * `__func__` should be used, and `__LINE__` for `linenum`. This is to avoid 
 * duplicated test descriptions.
 *
 * Not meant to be called directly, but via the delete_logfile() macro that 
 * logs the line number automatically.
 *
 * Returns 1 if anything failed, otherwise 0.
 */

static int delete_logfile_func(const char *file, const int linenum)
{
	int result;
	char *hostname_log;

	if (!strstr(getenv("HOME"), LST_TMPDIR)) {
		lst_bail_out("%s(): The string \"%s\" was not" /* gncov */
		             " found in the HOME environment variable, will"
		             " not delete the log file.",
		             __func__, LST_TMPDIR);
	}

	hostname_log = hostname_logfile(NULL);
	if (hostname_log) {
		if (lst_file_exists(hostname_log))
			OK_SUCCESS_L(remove(hostname_log), file, linenum,
			             "Delete the log file");
		free(hostname_log);
	} else {
		failed_ok("hostname_logfile()"); /* gncov */
	}

	if (!lst_file_exists(logfile))
		return 0;

	result = remove(logfile);
	OK_SUCCESS_L(result, file, linenum, "Delete log file");
	if (result)
		diag_errno(); /* gncov */

	return !!result;
}

/*
 * generate_tags_regexp() - Used by generate_line_regexp(). Returns an 
 * allocated string with all non-NULL `tag` elements in `entry` up to the first 
 * NULL element. Each element is surrounded with "<tag>" and "</tag>", and all 
 * "<tag>...</tag>" are surrounded by 1 space (" ") except the last one. 
 * Returns NULL if any error occurs.
 */

static char *generate_tags_regexp(const struct Entry *entry)
{
	unsigned int ui, tag_count = 0;
	size_t tag_lengths = 0, elem_len = strlen(" <tag></tag>"), bufsize;
	char *buf;

	assert(entry);

	if (!entry->tag[0])
		return mystrdup("");

	for (ui = 0; entry->tag[ui]; ui++) {
		tag_count++;
		tag_lengths += strlen(entry->tag[ui]);
	}
	bufsize = tag_count * elem_len + tag_lengths + 1;
	buf = malloc(bufsize);
	if (!buf)
		return NULL; /* gncov */
	memset(buf, 0, bufsize);

	for (ui = 0; ui < tag_count; ui++) {
		strcat(buf, " <tag>");
		strcat(buf, entry->tag[ui]);
		strcat(buf, "</tag>");
	}

	return buf;
}

/*
 * generate_line_regexp() - Returns a pointer to an allocated string with a 
 * `<suuid>...</suuid>` regexp generated from the data in `entry`. `count` is 
 * the expected number of lines and is used as a repetition count at the end of 
 * the regexp. Returns NULL if anything fails.
 */

static char *generate_line_regexp(const struct Entry *entry,
                                  const unsigned int count)
{
	char *tag_str = NULL, *txt_str = NULL, *sess_elems = NULL,
	     *r_entry = NULL;

	assert(entry);

	if (!count)
		return mystrdup("\n");

	tag_str = generate_tags_regexp(entry);
	if (!tag_str) {
		failed_ok("generate_tags_regexp()"); /* gncov */
		goto cleanup; /* gncov */
	}
	txt_str = entry->txt && *entry->txt
		? lst_allocstr(" <txt>%s</txt>", entry->txt)
		: mystrdup("");
	if (!txt_str)
		goto cleanup; /* gncov */

	sess_elems = create_sess_xml(entry);

	r_entry = lst_allocstr("(<suuid"
	                       " t=\"%s\""
	                       " u=\"%s\">"
	                       "%s"
	                       "%s"
	                       " <host>%s</host>"
	                       " <cwd>%s</cwd>"
	                       " <user>%s</user> "
	                       "%s"
	                       "</suuid>\n){%u}",
	                       *entry->date ? entry->date : R_TIMESTAMP,
	                       *entry->uuid ? entry->uuid : R_UUID,
	                       tag_str,
	                       txt_str,
	                       entry->host ? entry->host : "[^<]+",
	                       entry->cwd ? entry->cwd : "[^<]+",
	                       entry->user ? entry->user : "[^<]+",
	                       sess_elems,
	                       count);
	if (!r_entry) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}

cleanup:
	free(sess_elems);
	free(txt_str);
	free(tag_str);

	return r_entry;
}

/*
 * diag_sess_array/() - Prints all non-NULL values of a `Struct sess` array. 
 * Returns nothing.
 */

static void diag_sess_array(const struct Sess *sess) /* gncov */
{
	size_t i;

	assert(sess); /* gncov */

	for (i = 0; i < MAX_SESS; i++) { /* gncov */
		if (sess[i].desc) /* gncov */
			lst_diag("sess[%zu].desc: \"%s\"", /* gncov */
			         i, sess[i].desc); /* gncov */
		if (sess[i].uuid) /* gncov */
			lst_diag("sess[%zu].uuid: \"%s\"", /* gncov */
			         i, sess[i].uuid); /* gncov */
	}
} /* gncov */

/*
 * verify_logfile_func() - Verifies that the contents in the log file defined 
 * in the file-static variable `logfile` corresponds to the data in `entry` and 
 * that the number of entries is `uuid_count` is correct. `desc` is a test 
 * description, and can use printf escapes.
 *
 * Not meant to be called directly, but via the verify_logfile() macro that 
 * logs the line number automatically.
 *
 * Returns 0 if ok, or 1 if anything fails.
 */

static int verify_logfile_func(const char *file, const int linenum,
                               const struct Entry *entry,
                               const unsigned int uuid_count,
                               const char *desc, ...)
{
	char *r_entry = NULL, *r_file = NULL, *pattern = NULL,
	     *contents = NULL, *log_file = NULL;
	int retval = 1, result;
	regex_t regexp;
	va_list ap;

	assert(entry);
	assert(desc);
	assert(*desc);

	r_entry = generate_line_regexp(entry, uuid_count);
	if (!r_entry) {
		failed_ok("generate_line_regexp()"); /* gncov */
		goto cleanup; /* gncov */
	}
	r_file = lst_allocstr("<\\?xml version=\"1\\.0\" encoding=\"UTF-8\"\\?>\n"
	                      "<!DOCTYPE suuids SYSTEM \"dtd/suuids\\.dtd\">\n"
	                      "<suuids>\n"
	                      "%s"
	                      "</suuids>\n", uuid_count ? r_entry : "");
	if (!r_file) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}

	pattern = lst_allocstr(r_file, uuid_count);
	if (!pattern) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	result = regcomp(&regexp, pattern, REG_EXTENDED);
	if (result) {
		char errbuf[1024];

		regerror(result, &regexp, errbuf, sizeof(errbuf)); /* gncov */
		OK_ERROR_L(file, linenum, /* gncov */
		           "%s():%d: regcomp() failed: %s",
		           __func__, __FILE__, __LINE__, errbuf);
		regfree(&regexp); /* gncov */
		goto cleanup; /* gncov */
	}
	if (entry->host) {
		log_file = lst_allocstr("%s/%s/%s%s",
		                        LST_TMPDIR, LOGDIR_NAME, entry->host,
		                        LOGFILE_EXTENSION);
	} else {
		log_file = mystrdup(logfile);
	}
	if (!log_file) {
		failed_ok("lst_allocstr() or mystrdup()"); /* gncov */
		goto cleanup; /* gncov */
	}
	contents = lst_read_from_file(log_file);
	if (!contents) {
		failed_ok("lst_read_from_file()"); /* gncov */
		lst_diag("test %d: log_file = \"%s\"", /* gncov */
		         lst_testnum, log_file);
	} else {
		result = regexec(&regexp, contents, 0, NULL, 0);
		va_start(ap, desc);
		if (lst_ok_va(!!result, file, linenum, desc, ap)) {
			lst_diag("Expected sess values:"); /* gncov */
			diag_sess_array(entry->sess); /* gncov */
			lst_diag(""); /* gncov */
		}
		va_end(ap);
		if (result) {
			lst_diag("Contents of \"%s\":\n\n%s", /* gncov */
			         log_file, contents);
			lst_diag("regexp = \"%s\"", pattern); /* gncov */
		}
	}
	regfree(&regexp);

	retval = 0;

cleanup:
	free(contents);
	free(log_file);
	free(pattern);
	free(r_file);
	free(r_entry);

	return retval;
}

/*
 * init_tempdir_func() - Populates the temporary work directory defined in 
 * LST_TMPDIR with an rc file and a directory with the name defined in 
 * `LOGDIR_NAME`. Returns 0 if ok, or 1 if anything failed.
 */

static int init_tempdir_func(const char *file, const int linenum)
{
	struct Rc rc;
	int result;

	init_rc(&rc);
	rc.hostname = HNAME;
	OK_SUCCESS_L(result = create_rcfile(rcfile, &rc), file, linenum,
	             "Create rcfile");
	if (result) {
		lst_diag("%s(): Cannot create rcfile \"%s\"," /* gncov */
		         " skipping tests: %s",
		         __func__, rcfile, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return 1; /* gncov */
	}

	OK_SUCCESS_L(result = mkdir(LST_TMPDIR "/" LOGDIR_NAME, 0777), file, linenum,
	             "mkdir %s", LOGDIR_NAME);
	if (result) {
		lst_diag("Cannot create %s/ directory, skipping" /* gncov */
		     " tests: %s", LOGDIR_NAME, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return 1; /* gncov */
	}

	return 0;
}

/*
 * cleanup_tempdir() - Delete all known filesystem entries in the temporary 
 * work directory defined in LST_TMPDIR. Expects `linenum` to be the `__LINE__` 
 * value from a parent function. Returns nothing.
 */

static void cleanup_tempdir(const char *file, const int linenum)
{
	lst_cleanup_tempdir(file, linenum);
	delete_logfile_func(file, linenum);
	if (lst_file_exists(LST_TMPDIR "/" LOGDIR_NAME))
		OK_SUCCESS_L(rmdir(LST_TMPDIR "/" LOGDIR_NAME), file, linenum,
		             "Delete %s/%s", LST_TMPDIR, LOGDIR_NAME);
	if (lst_file_exists(rcfile))
		OK_SUCCESS_L(remove(rcfile), file, linenum,
		             "Delete rc file");
}

/******************************************************************************
                 Function tests, no temporary directory needed
******************************************************************************/

/*
 * chk_cu() - Used by test_count_uuids(). Verifies that count_uuids() returns 
 * `count` number of UUIDs in `s` with the separator `sep`. `desc` is a short 
 * test description. Returns nothing.
 */

static void chk_cu(const char *file, const int linenum, const char *s,
                   const char *sep, unsigned long count, const char *desc)
{
	unsigned long res;

	assert(s);
	assert(sep);
	assert(desc);
	assert(*desc);

	res = count_uuids(s, sep);
	OK_EQUAL_L(res, count, file, linenum, "%s", desc);
	print_gotexp_ulong(res, count);
}

/*
 * test_count_uuids() - Tests the count_uuids() function. Returns nothing.
 */

static void test_count_uuids(void)
{
#define U  "da99fa2c-69bd-11f0-8ac5-83850402c3ce"
	lst_diag("Test count_uuids()");

#define chk_cu(s, sep, count, desc)  \
        chk_cu(__FILE__, __LINE__, (s), (sep), (count), (desc))

	chk_cu(U "\n", "\n", 1, "1 UUID with \\n");
	chk_cu(U "\n" U "\n", "\n", 2, "2 UUIDs with \\n");
	chk_cu(U, "\n", 0, "1 UUID, missing \\n");
	chk_cu(U "  ", " ", 1, "1 UUID, extra space");
	chk_cu(U " ", "  ", 0, "1 UUID, missing 1 space from separator");
	chk_cu("a" U " ", " ", 0, "1 UUID, 'a' in front");
	chk_cu(U "a", "b", 0, "1 UUID, separator doesn't match");
	chk_cu(U "a" U "a" U "b" U "a" U "a", "a", 2,
	       "5 UUIDs, separator 3 doesn't match");
	chk_cu(U, "", 1, "1 UUID, empty separator");
	chk_cu(U U U U U U U U U U, "", 10, "10 UUIDs, empty separator");
	chk_cu("da99fa2c-69bd-11f0-8ac5-83850402c3c", "a", 0,
	       "1 UUID which is 1 char too short, separator is 'a'");

#undef chk_cu
#undef U
}

                               /*** suuid.c ***/

/*
 * test_std_strerror() - Tests the std_strerror() function. Returns nothing.
 */

static void test_std_strerror(void)
{
	lst_diag("Test std_strerror()");
	OK_STRCMP(std_strerror(EACCES), "Permission denied",
	          "std_strerror(EACCES) is as expected");
}

                              /*** logfile.c ***/

/*
 * chk_csx() - Used by test_create_sess_xml(). Verifies that the values in 
 * `sess` results in the string `exp`. `desc` is a short test description. 
 * Returns nothing.
 */

static void chk_csx(const char *file, const int linenum,
                    const struct Sess *sess, const char *exp,
                    const char *desc)
{
	struct Entry entry;
	char *result;
	int i;

	assert(sess);
	assert(exp);
	assert(desc);
	assert(*desc);

	init_xml_entry(&entry);
	for (i = 0; i < MAX_SESS; i++) {
		entry.sess[i].uuid = sess[i].uuid;
		entry.sess[i].desc = sess[i].desc;
	}
	OK_NOTNULL_L(result = create_sess_xml(&entry), file, linenum,
	             "Generate sess array, %s", desc);
	if (!result) {
		failed_ok("create_sess_xml()"); /* gncov */
		return; /* gncov */
	}
	OK_STRCMP_L(result, exp, file, linenum, "The sess array is correct");
	print_gotexp(result, exp);
	free(result);
}

/*
 * test_create_sess_xml() - Tests the create_sess_xml() function. Returns 
 * nothing.
 */

static void test_create_sess_xml(void)
{
	struct Sess sess[MAX_SESS];

	lst_diag("Test create_sess_xml()");

#define chk_csx(sess, exp, desc)  \
        chk_csx(__FILE__, __LINE__, (sess), (exp), (desc))

	init_sess_array(sess);
	chk_csx(sess, "", "No sess elements");

	sess[0].uuid = "5175c9c8-5f82-11f0-a282-83850402c3ce";
	chk_csx(sess, "<sess>5175c9c8-5f82-11f0-a282-83850402c3ce</sess> ",
	        "1 sess element, uuid only");

	sess[1].uuid = "cd2c846c-5f82-11f0-903a-83850402c3ce";
	chk_csx(sess, "<sess>5175c9c8-5f82-11f0-a282-83850402c3ce</sess> "
	              "<sess>cd2c846c-5f82-11f0-903a-83850402c3ce</sess> ",
	        "2 sess elements, uuid only");

	sess[0].desc = "desc_1";
	chk_csx(sess,
	        "<sess desc=\"desc_1\">5175c9c8-5f82-11f0-a282-83850402c3ce</sess> "
	        "<sess>cd2c846c-5f82-11f0-903a-83850402c3ce</sess> ",
	        "2 sess elements, 1 desc");

	sess[1].desc = "desc_2";
	chk_csx(sess,
	        "<sess desc=\"desc_1\">5175c9c8-5f82-11f0-a282-83850402c3ce</sess> "
	        "<sess desc=\"desc_2\">cd2c846c-5f82-11f0-903a-83850402c3ce</sess> ",
	        "2 sess elements, 2 descs");

#undef chk_csx
}

                              /*** rcfile.c ***/

/*
 * chk_hk() - Used by test_has_key(). Verifies that `has_key(line, keyword)` 
 * returns `exp`. Returns nothing.
 */

static void chk_hk(const char *file, const int linenum, const char *line,
                   const char *keyword, const char *exp)
{
	const char *result;

	assert(line);
	assert(keyword);
	assert(*keyword);

	result = has_key(line, keyword);
	if (!result || !exp) {
		OK_EQUAL_L(result, exp, file, linenum,
		           "has_key(\"%s\", \"%s\") (NULL check)",
		           line, keyword);
		print_gotexp(result, exp);
		return;
	}
	OK_STRCMP_L(result, exp, file, linenum,
	            "has_key(\"%s\", \"%s\")", line, keyword);
	print_gotexp(result, exp);
}

/*
 * test_has_key() - Tests the has_key() function. Returns nothing.
 */

static void test_has_key(void)
{
	lst_diag("Test has_key()");

#define chk_hk(line, keyword, exp)  \
        chk_hk(__FILE__, __LINE__, (line), (keyword), (exp))

	chk_hk("hostname = abc", "hostname", "abc");
	chk_hk("hostname=abc", "hostname", "abc");
	chk_hk("hostname= abc", "hostname", "abc");
	chk_hk("hostname =abc", "hostname", "abc");
	chk_hk("hostname     =    abc", "hostname", "abc");
	chk_hk("hostname=    abc", "hostname", "abc");
	chk_hk("hostname =", "hostname", "");
	chk_hk("hostname=", "hostname", "");
	chk_hk("# hostname = abc", "hostname", NULL);
	chk_hk("hostname: abc", "hostname", NULL);
	chk_hk("hostname:abc", "hostname", NULL);
	chk_hk("macaddr = abc", "hostname", NULL);
	chk_hk("unknown = abc", "unknown", "abc");
	chk_hk("abc==def", "abc", "=def");
	chk_hk("abc = = def ", "abc", "= def ");

#undef chk_hk
}

                              /*** sessvar.c ***/

/*
 * chk_gsi() - Used by test_get_sess_info(). Verifies that the value `env` in 
 * the environment variable defined by ENV_SESS results in the XML in `exp`. 
 * Returns nothing.
 */

static void chk_gsi(const char *file, const int linenum, const char *env,
                    const char *exp, const char *desc)
{
	struct Entry entry;
	char *chk_env, *result = NULL;

	assert(env);
	assert(exp);
	assert(desc);
	assert(*desc);

	lst_diag("%s", desc);

	if (OK_SUCCESS_L(setenv(ENV_SESS, env, 1), file, linenum,
	                 "Set the %s environment variable", ENV_SESS)) {
		lst_diag("Cannot set the %s envvar: %s", /* gncov */
		         ENV_SESS, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return; /* gncov */
	}
	chk_env = getenv(ENV_SESS);
	OK_NOTNULL_L(chk_env, file, linenum, "getenv(\"%s\") is not NULL", ENV_SESS);
	if (!chk_env)
		return; /* gncov */
	OK_STRCMP_L(chk_env, env, file, linenum, "%s is correct", ENV_SESS);

	init_xml_entry(&entry);
	if (get_sess_info(&entry)) {
		failed_ok("get_sess_info()"); /* gncov */
		return; /* gncov */
	}

	OK_NOTNULL_L(result = create_sess_xml(&entry), file, linenum,
	                                      "Extract info from %s",
	                                      ENV_SESS);
	if (!result) {
		failed_ok("create_sess_xml()"); /* gncov */
		goto cleanup; /* gncov */
	}
	trim_str_end(result);
	OK_STRCMP_L(result, exp, file, linenum, "Generated XML is correct");
	print_gotexp(result, exp);

cleanup:
	free(result);
	free_sess(&entry);
}

/*
 * test_get_sess_info() - Tests the get_sess_info() function. Returns nothing.
 */

static void test_get_sess_info(void)
{
	lst_diag("Test get_sess_info()");

#define chk_gsi(env, exp, desc)  \
        chk_gsi(__FILE__, __LINE__, (env), (exp), (desc))

	chk_gsi("", "", "Empty string");
	chk_gsi("27538da4-fc68-11dd-996d-000475e441b9",
	        "<sess>27538da4-fc68-11dd-996d-000475e441b9</sess>",
	        "1 single UUID");
	chk_gsi("ssh-agent/da700fd8-43eb-11e2-889a-0016d364066c,",
	        "<sess desc=\"ssh-agent\">da700fd8-43eb-11e2-889a-0016d364066c</sess>",
	        "\"ssh-agent/\" prefix and comma at the end");
	chk_gsi("ssh-agent/da700fd8-43eb-11e2-889a-0016d364066c,"
	        "dingle©/4c66b03a-43f4-11e2-b70d-0016d364066c,",
	        "<sess desc=\"ssh-agent\">da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess desc=\"dingle©\">4c66b03a-43f4-11e2-b70d-0016d364066c</sess>",
	        "\"ssh-agent\" and \"dingle©\"");
	chk_gsi("abc", "", "Variable doesn't contain any UUIDs");
	chk_gsi("abcdef;b/4c66b03a-43f4-11e2-b70d-0016d364066c",
	        "<sess desc=\"b\">4c66b03a-43f4-11e2-b70d-0016d364066c</sess>",
	        "Everything before the semicolon is gone");
	chk_gsi("ssh-agent/da700fd8-43eb-11e2-889a-0016d364066c",
	        "<sess desc=\"ssh-agent\">da700fd8-43eb-11e2-889a-0016d364066c</sess>",
	        "With \"ssh-agent\", missing comma");
	chk_gsi("/da700fd8-43eb-11e2-889a-0016d364066c",
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess>",
	        "Missing name and comma, but has slash");
	chk_gsi("ee5db39a-43f7-11e2-a975-0016d364066c,"
	        "/da700fd8-43eb-11e2-889a-0016d364066c",
	        "<sess>ee5db39a-43f7-11e2-a975-0016d364066c</sess> "
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess>",
	        "Contains 2 UUIDs; latter missing name and comma, but has slash");
	chk_gsi("ee5db39a-43f7-11e2-a975-0016d364066c"
	        "da700fd8-43eb-11e2-889a-0016d364066c",
	        "<sess>ee5db39a-43f7-11e2-a975-0016d364066c</sess> "
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess>",
	        "2 UUIDs smashed together");
	chk_gsi("da700fd8-43eb-11e2-889a-0016d364066c"
	        "abc"
	        "ee5db39a-43f7-11e2-a975-0016d364066c",
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess desc=\"abc\">ee5db39a-43f7-11e2-a975-0016d364066c</sess>",
	        "2 UUIDs, only separated by \"abc\"");
	chk_gsi("da700fd8-43eb-11e2-889a-0016d364066c"
	        "abc/ee5db39a-43f7-11e2-a975-0016d364066c",
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess desc=\"abc\">ee5db39a-43f7-11e2-a975-0016d364066c</sess>",
	        "2 UUIDs, separated by \"abc/\"");
	chk_gsi("da700fd8-43eb-11e2-889a-0016d364066c"
	        "ee5db39a-43f7-11e2-a975-0016d364066c"
	        "abc",
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess>ee5db39a-43f7-11e2-a975-0016d364066c</sess>",
	        "2 UUIDs together, 'abc' at EOS");
	chk_gsi("da700fd8-43eb-11e2-889a-0016d364066c"
	        ",,ee5db39a-43f7-11e2-a975-0016d364066c",
	        "<sess>da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess>ee5db39a-43f7-11e2-a975-0016d364066c</sess>",
	        "2 UUIDs separated by 2 commas");
	chk_gsi(",,,,,"
	        "abc/da700fd8-43eb-11e2-889a-0016d364066c"
	        ",,,,,,,,,,"
	        "def/ee5db39a-43f7-11e2-a975-0016d364066c"
	        ",,%..¤¤¤%¤,,,",
	        "<sess desc=\"abc\">da700fd8-43eb-11e2-889a-0016d364066c</sess> "
	        "<sess desc=\"def\">ee5db39a-43f7-11e2-a975-0016d364066c</sess>",
	        "Lots of commas+punctuation and 2 UUIDs with descs");
	chk_gsi("5f650dac-4404-11e2-8e0e-0016d364066c"
	        "5f660e28-4404-11e2-808e-0016d364066c"
	        "5f66ef14-4404-11e2-8b45-0016d364066c"
	        "5f67e266-4404-11e2-a6f8-0016d364066c",
	        "<sess>5f650dac-4404-11e2-8e0e-0016d364066c</sess> "
	        "<sess>5f660e28-4404-11e2-808e-0016d364066c</sess> "
	        "<sess>5f66ef14-4404-11e2-8b45-0016d364066c</sess> "
	        "<sess>5f67e266-4404-11e2-a6f8-0016d364066c</sess>",
	        "4 UUIDs, no separators");
	chk_gsi("5f650dac-4404-11e2-8e0e-0016d364066c"
	        "abc"
	        "5f660e28-4404-11e2-808e-0016d364066c"
	        "5f66ef14-4404-11e2-8b45-0016d364066c,"
	        "nmap/5f67e266-4404-11e2-a6f8-0016d364066c",
	        "<sess>5f650dac-4404-11e2-8e0e-0016d364066c</sess> "
	        "<sess desc=\"abc\">5f660e28-4404-11e2-808e-0016d364066c</sess> "
	        "<sess>5f66ef14-4404-11e2-8b45-0016d364066c</sess> "
	        "<sess desc=\"nmap\">5f67e266-4404-11e2-a6f8-0016d364066c</sess>",
	        "4 UUIDs, \"abc\" separates the first 2, last one has desc");
	chk_gsi("ssh-agent/fea9315a-43d6-11e2-8294-0016d364066c,"
	        "logging/febfd0f4-43d6-11e2-9117-0016d364066c,"
	        "screen/0e144c10-43d7-11e2-9833-0016d364066c,"
	        "ti/152d8f16-4409-11e2-be17-0016d364066c,",
	        "<sess desc=\"ssh-agent\">fea9315a-43d6-11e2-8294-0016d364066c</sess> "
	        "<sess desc=\"logging\">febfd0f4-43d6-11e2-9117-0016d364066c</sess> "
	        "<sess desc=\"screen\">0e144c10-43d7-11e2-9833-0016d364066c</sess> "
	        "<sess desc=\"ti\">152d8f16-4409-11e2-be17-0016d364066c</sess>",
	        "4 UUIDs, all with desc");

#undef chk_gsi
}

                              /*** strings.c ***/

/*
 * test_mystrdup() - Tests the mystrdup() function. Returns nothing.
 */

static void test_mystrdup(void)
{
	const char *txt = "Test string";
	char *s;

	lst_diag("Test mystrdup()");
	OK_NULL(mystrdup(NULL), "mystrdup(NULL) == NULL");

	s = mystrdup(txt);
	if (!s) {
		failed_ok("mystrdup()"); /* gncov */
		return; /* gncov */
	}
	OK_STRCMP(s, txt, "mystrdup(): Strings are identical");
	free(s);
}

/*
 * test_string_to_lower() - Tests the string_to_lower() function. Returns 
 * nothing.
 */

static void test_string_to_lower(void)
{
	char s1[] = "ABCÅÆØ";

	lst_diag("Test string_to_lower()");
	OK_NULL(string_to_lower(NULL), "string_to_lower(NULL)");
	OK_STRCMP(string_to_lower(s1), "abcÅÆØ",
	          "string_to_lower(\"ABCÅÆØ\")");
	print_gotexp(s1, "abcÅÆØ");
}

                               /*** uuid.c ***/

/*
 * chk_vu() - Used by test_valid_uuid(). Checks that `valid_uuid(uuid, 
 * check_len)` returns `exp_valid`. Returns nothing.
 */

static void chk_vu(const char *file, const int linenum, const char *uuid,
                   const bool check_len, const bool exp_valid)
{
	bool res;

	assert(uuid);
	res = valid_uuid(uuid, check_len);
	OK_EQUAL_L(res, exp_valid, file, linenum,
	           "valid_uuid(\"%s\", %s) should return %s",
	           uuid, check_len ? "true" : "false",
	           exp_valid ? "true" : "false");
}

/*
 * test_valid_uuid() - Tests the valid_uuid() function. Returns nothing.
 */

static void test_valid_uuid(void)
{
	lst_diag("Test valid_uuid()");
#define chk_vu(uuid, check_len, exp_valid)  \
        chk_vu(__FILE__, __LINE__, (uuid), (check_len), (exp_valid));

	chk_vu("acdaf974-e78e-11e7-87d5-f74d993421b0", true, true);
	chk_vu("acdaf974-e78e-11e7-87d5-f74d993421b0123", false, true);
	chk_vu("acdaf974-e78e-11e7-87d5-f74d993421b0123", true, false);
	chk_vu("c9ffa9cb-708d-454b-b1f2-f18f609cb825", true, false);

#undef chk_vu
}

/*
 * chk_ivd() - Used by test_is_valid_date(). Checks that `is_valid_date(date, 
 * check_len)` returns the value in `exp`. Returns nothing.
 */

static void chk_ivd(const char *file, const int linenum, const char *date,
                    const bool check_len, const int exp)
{
	int res;

	assert(date);
	res = is_valid_date(date, check_len);
	OK_EQUAL_L(res, exp, file, linenum,
	           "is_valid_date(\"%s\", %s), expecting %d",
	           date, check_len ? "true" : "false", exp);
}

/*
 * test_is_valid_date() - Tests the is_valid_date() function. Returns nothing.
 */

static void test_is_valid_date(void)
{
	lst_diag("Test is_valid_date()");

#define chk_ivd(date, check_len, exp)  \
        chk_ivd(__FILE__, __LINE__, (date), (check_len), (exp))

	chk_ivd("2017-12-23T02:33:57Z", true, 0);
	chk_ivd("2017-12-23T02:33:57Z", false, 0);
	chk_ivd("2017-12-23T02:33:57.1234567Z", true, 1);
	chk_ivd("2017-12-23T02:33:57.1234567Z", false, 1);
	chk_ivd("2017-12-23T02:33:57.1234567Zabcd", false, 1);

#undef chk_ivd
}

/*
 * chk_ud() - Used by test_uuid_date(). The function first checks that 
 * uuid_date() returns the correct value, i.e. that `uuid` is a valid v1 UUID. 
 * This value is specified in `exp_ret`: 0 if uuid_date() is expected to return 
 * NULL, otherwise 1. It then checks that the generated timestamp is as 
 * expected.
 *
 * Returns nothing.
 */

static void chk_ud(const char *file, const int linenum, const char *uuid,
                   const int exp_ret, const char *exp_date)
{
	int ret;
	char buf[DATE_LENGTH + 1];

	assert(uuid);
	assert(exp_date);

	ret = !!uuid_date(buf, uuid);
	OK_EQUAL_L(ret, exp_ret, file, linenum,
	           "uuid_date(): \"%s\" is%s a valid v1 UUID",
	           uuid, exp_ret ? "" : " not");
	if (!ret)
		return;
	OK_STRCMP_L(buf, exp_date, file, linenum, "Date string is correct", uuid);
	print_gotexp(buf, exp_date);
}

/*
 * test_uuid_date() - Tests the uuid_date() function. Returns nothing.
 */

static void test_uuid_date(void)
{
	lst_diag("Test uuid_date()");

#define chk_ud(uuid, exp_ret, exp_date)  \
        chk_ud(__FILE__, __LINE__, (uuid), (exp_ret), (exp_date))

	chk_ud("00000000-0000-11e7-87d5-f74d993421b0", 1,
	       "2017-03-03T10:56:05.8089472Z");
	chk_ud("acdaf974-e78e-11e7-87d5-f74d993421b0", 1,
	       "2017-12-23T03:09:22.9493620Z");
	chk_ud("notvalid", 0, "");
	chk_ud("", 0, "");
	chk_ud("c9ffa9cb-708d-454b-b1f2-f18f609cb825", 0, "");
	chk_ud("acdaf974-e78e-11e7-87d5-g74d993421b0", 0, "");

#undef chk_ud
}

/******************************************************************************
                   Function tests, use a temporary directory
******************************************************************************/

                                 /* tests.c */

/*
 * test_create_file() - Tests the create_file() function. Returns nothing.
 */

static void test_create_file(void)
{
	const char *desc, *file, *res, *data;
	struct stat sb;
	char *s;

	lst_diag("Test create_file()");

	OK_TRUE(lst_file_exists(LST_TMPDIR), "%s exists", LST_TMPDIR);
	OK_NULL(create_file(LST_TMPDIR, NULL),
	        "create_file(%s), but it's already a directory", LST_TMPDIR);
	OK_EQUAL(errno, EISDIR, "errno is EISDIR");
	if (errno != EISDIR)
		diag_errno(); /* gncov */
	errno = 0;

	desc = "create_file() with NULL creates empty file";
	file = LST_TMPDIR "/emptyfile";
	OK_NOTNULL(res = create_file(file, NULL), "%s (exec)", desc);
	if (!res) {
		diag_errno(); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_STRCMP(res, "", "%s (retval)", desc);
	if (stat(file, &sb)) {
		failed_ok("stat()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_EQUAL(sb.st_size, 0, "%s is empty", file);
	OK_SUCCESS(remove(file), "Delete %s", file);

	desc = "create_file() with test data";
	data = "Test data\n";
	file = LST_TMPDIR "/datafile";
	OK_NOTNULL(res = create_file(file, data), "%s (exec)", desc);
	if (!res) {
		diag_errno(); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_STRCMP(res, data, "%s (retval)", desc);
	OK_NOTNULL(s = lst_read_from_file(file), "Read data from file");
	if (!s)
		diag_errno(); /* gncov */
	else
		OK_STRCMP(s, data, "Data from file is correct");
	free(s);

cleanup:
	OK_SUCCESS(remove(file), "Delete %s", file);
}

                                 /* suuid.c */

/*
 * test_myerror() - Tests the myerror() function. Returns nothing.
 */

static void test_myerror(void)
{
	int res, len_stderr;
	const char *desc;
	char *orig_progname = progname, *exp_stderr;

	lst_diag("Test myerror()");

	desc = "myerror() with float";
	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		return; /* gncov */
	}
	errno = EACCES;
	progname = lst_execname;
	res = myerror("Test with float: %.5f", 3.14159);
	progname = orig_progname;
	lst_restore_output_files();
	OK_EQUAL(errno, 0, "%s (errno)", desc);
	print_gotexp_int(errno, 0);
	exp_stderr = lst_allocstr("%s: Test with float: 3.14159: Permission"
	                          " denied\n", lst_execname);
	if (!exp_stderr) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	len_stderr = (int)strlen(exp_stderr);
	verify_output_files(desc, "", exp_stderr);
	OK_EQUAL(res, len_stderr, "%s (retval)", desc);
	print_gotexp_int(res, len_stderr);
	cleanup_tempdir(__FILE__, __LINE__);
	free(exp_stderr);
}

                              /*** environ.c ***/

/*
 * test_get_log_prefix() - Tests the get_log_prefix() function. Returns 
 * nothing.
 */

static void test_get_log_prefix(void)
{
	struct Rc rc;
	struct Options o = opt_struct();
	char *hostname, *result = NULL, *exp = NULL, *dir = NULL,
	     *orig_progname = progname;
	const char *desc;

	lst_diag("Test get_log_prefix()");

	init_rc(&rc);
	rc.hostname = HNAME;
	hostname = get_hostname(&rc);

	desc = "get_log_prefix() with default values";

	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		return; /* gncov */
	}
	result = get_log_prefix(&rc, &o, LOGFILE_EXTENSION);
	lst_restore_output_files();

	if (!result) {
		failed_ok("get_log_prefix()"); /* gncov */
		goto cleanup; /* gncov */
	}

	dir = getpath();
	if (!dir) {
		failed_ok("getpath()"); /* gncov */
		goto cleanup; /* gncov */
	}
	exp = lst_allocstr("%s/%s/%s/%s%s",
	                   dir, LST_TMPDIR, LOGDIR_NAME, hostname,
	                   LOGFILE_EXTENSION);
	if (!exp) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_STRCMP(result, exp, "%s (retval)", desc);
	print_gotexp(result, exp);
	free(exp);
	free(result);
	verify_output_files(desc, "", "");

	desc = "get_log_prefix() with slash in rc.hostname";

	rc.hostname = "with/slash";
	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		goto cleanup; /* gncov */
	}
	progname = lst_execname;
	result = get_log_prefix(&rc, &o, LOGFILE_EXTENSION);
	progname = orig_progname;
	lst_restore_output_files();
	OK_NULL(result, "%s (retval)", desc);

	exp = lst_str_replace(EXECSTR ": Got invalid hostname:"
	                      " \"with/slash\"\n", EXECSTR, lst_execname);
	if (!exp) {
		failed_ok("lst_str_replace()"); /* gncov */
		goto cleanup; /* gncov */
	}
	verify_output_files(desc, "", exp);

cleanup:
	free(exp);
	free(result);
	free(dir);
}

                              /*** genuuid.c ***/

/*
 * test_fill_entry_struct() - Tests the fill_entry_struct() function. Returns 
 * nothing.
 */

static void test_fill_entry_struct(void)
{
	size_t bufsize = 1 + (UUID_LENGTH + 1) * (MAX_SESS + 1) + 1,
	       t, buf_len;
	char *buf, *p, *bufchk, *desc = NULL, *exp_stderr = NULL,
	     *orig_progname = progname;
	int res;
	struct Entry entry;
	struct Rc rc;
	struct Options opt = opt_struct();

	lst_diag("Test fill_entry_struct()");

	buf = malloc(bufsize);
	if (!buf) {
		failed_ok("malloc()"); /* gncov */
		return; /* gncov */
	}

	p = buf;
	*p++ = ',';
	for (t = 0; t < MAX_SESS + 1; t++) {
		generate_uuid(p);
		p += UUID_LENGTH;
		*p++ = ',';
	}
	*p = '\0';
	OK_SUCCESS(res = setenv(ENV_SESS, buf, 1),
	           "Init %s variable with MAX_SESS + 1 UUIDs", ENV_SESS);
	if (res) {
		lst_diag("Cannot set %s variable: %s", /* gncov */
		         ENV_SESS, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	bufchk = getenv(ENV_SESS);
	if (!bufchk) {
		failed_ok("getenv()"); /* gncov */
		goto cleanup; /* gncov */
	}
	buf_len = strlen(bufchk);
	OK_EQUAL(buf_len, bufsize - 1,
	         "Length of the %s variable is %zu bytes",
	         ENV_SESS, bufsize - 1);

	init_xml_entry(&entry);
	init_rc(&rc);
	rc.hostname = HNAME;

	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		goto cleanup; /* gncov */
	}
	progname = lst_execname;
	res = fill_entry_struct(&entry, &rc, &opt);
	progname = orig_progname;
	lst_restore_output_files();

	desc = lst_allocstr("%s contains more than %u UUIDs",
	                    ENV_SESS, MAX_SESS);
	if (!desc) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_EQUAL(res, 1, "%s (retval)", desc);
	exp_stderr = lst_allocstr("%s: Maximum number of sess entries (%u)"
	                          " exceeded\n", lst_execname, MAX_SESS);
	verify_output_files(desc, "", exp_stderr);
	unset_env(ENV_SESS);

cleanup:
	free(exp_stderr);
	free(desc);
	free(buf);
	free(entry.cwd);
	free_sess(&entry);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_create_and_log_uuids() - Tests the create_and_log_uuids() function. 
 * Returns nothing.
 */

static void test_create_and_log_uuids(void)
{
	struct Options o;
	const char *desc;
	char *s = NULL, *s2 = NULL, *orig_progname = progname;
	struct uuid_result result;
	struct Entry entry;

	lst_diag("Test create_and_log_uuids()");

	if (init_tempdir())
		return; /* gncov */

	lst_diag("o.uuid contains a valid UUID");

	desc = "create_and_log_uuids() with predefined UUID";
	o = opt_struct();
	o.uuid = "a06f9b42-69d4-11f0-9d7b-83850402c3ce";

	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		return; /* gncov */
	}
	result = create_and_log_uuids(&o);
	lst_restore_output_files();

	OK_TRUE(result.success, "%s (result.success)", desc);
	OK_EQUAL(result.count, 1, "%s (result.count)", desc);
	OK_STRCMP(result.lastuuid, o.uuid, "%s (result.lastuuid)", desc);

	s2 = lst_allocstr("%s\n", o.uuid);
	if (!s2) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	verify_output_files(desc, s2, "");
	free(s2);

	s = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	    "<!DOCTYPE suuids SYSTEM \"dtd/suuids.dtd\">\n"
	    "<suuids>\n"
	    "<suuid t=\"2025-07-26T03:57:19.4137410Z\""
	    " u=\"a06f9b42-69d4-11f0-9d7b-83850402c3ce\"> <host>";
	s2 = lst_read_from_file(logfile);
	if (!s2) {
		failed_ok("lst_read_from_file(logfile)"); /* gncov */
		s = NULL; /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NOTNULL(strstr(s2, s), "%s (log file)", desc);
	free(s2);
	s = s2 = NULL;
	delete_logfile();

	lst_diag("o.uuid contains an invalid UUID");

	desc = "create_and_log_uuids() with predefined invalid UUID";
	o.uuid = "a06f9b42-69d4-11f0-9d7b-83850402c3cg";

	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		goto cleanup; /* gncov */
	}
	progname = lst_execname;
	result = create_and_log_uuids(&o);
	progname = orig_progname;
	lst_restore_output_files();

	OK_FALSE(result.success, "%s (result.success)", desc);
	OK_EQUAL(result.count, 0, "%s (result.count)", desc);
	OK_STRCMP(result.lastuuid, "", "%s (result.lastuuid)", desc);
	s2 = lst_str_replace("process_uuid(): UUID"
	                 " \"a06f9b42-69d4-11f0-9d7b-83850402c3cg\" is not"
	                 " valid.\n"
	                 EXECSTR ": Generated only 0 of 1 UUIDs\n",
	                 EXECSTR, lst_execname);
	if (!s2) {
		failed_ok("lst_str_replace()"); /* gncov */
		goto cleanup; /* gncov */
	}
	verify_output_files(desc, "", s2);
	free(s2);

	init_xml_entry(&entry);
	verify_logfile(&entry, 0, "%s (log file)", desc);
	delete_logfile();

	lst_diag("o.uuid contains a v4 UUID");

	desc = "create_and_log_uuids() with predefined v4 UUID";
	o.uuid = "17dc339e-9e43-4032-bf8d-449db7b2547b";

	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		goto cleanup; /* gncov */
	}
	progname = lst_execname;
	result = create_and_log_uuids(&o);
	progname = orig_progname;
	lst_restore_output_files();

	OK_FALSE(result.success, "%s (result.success)", desc);
	OK_EQUAL(result.count, 0, "%s (result.count)", desc);
	OK_STRCMP(result.lastuuid, "", "%s (result.lastuuid)", desc);
	s2 = lst_str_replace("process_uuid(): UUID"
	                 " \"17dc339e-9e43-4032-bf8d-449db7b2547b\" is not"
	                 " valid.\n"
	                 EXECSTR ": Generated only 0 of 1 UUIDs\n",
	                 EXECSTR, lst_execname);
	if (!s2) {
		failed_ok("lst_str_replace()"); /* gncov */
		goto cleanup; /* gncov */
	}
	verify_output_files(desc, "", s2);
	verify_logfile(&entry, 0, "%s (log file)", desc);

cleanup:
	free(s);
	free(s2);
	cleanup_tempdir(__FILE__, __LINE__);
}

                                /*** io.c ***/

/*
 * test_read_from_fp() - Tests the read_from_fp() function. Returns nothing.
 */

static void test_read_from_fp(void)
{
	struct binbuf bb;
	const char *fname = LST_TMPDIR "/read-from-fp",
	           *txt = "Created by test_read_from_fp()\n";
	size_t len = strlen(txt);
	FILE *fp;
	char *res;

	lst_diag("Test read_from_fp()");
	binbuf_init(&bb);
	OK_NOTNULL(create_file(fname, txt), "Create %s", fname);
	OK_NOTNULL(fp = fopen(fname, "r"), "fopen() for %s", fname);
	OK_NOTNULL(res = read_from_fp(fp, &bb), "read_from_fp(fp, &bb)");
	OK_EQUAL(res, bb.buf, "read_from_fp() returns location of bb.buf");
	OK_STRCMP(bb.buf, txt, "Contents was read correctly");
	OK_EQUAL(bb.len, len, "bb.len is correct");
	OK_EQUAL(bb.alloc, BUFSIZ, "bb.alloc is BUFSIZ");
	OK_SUCCESS(fclose(fp), "fclose() for %s", fname);
	OK_SUCCESS(remove(fname), "Delete %s", fname);
	binbuf_free(&bb);
}

/*
 * test_read_from_file() - Tests the read_from_file() function. Returns 
 * nothing.
 */

static void test_read_from_file(void)
{
	char *p = NULL;
	int orig_errno;

	lst_diag("Test read_from_file()");

	p = read_from_file(LST_TMPDIR "/non-existing");
	orig_errno = errno;
	errno = 0;
	OK_NULL(p, "read_from_file(): Non-existing file, NULL is returned");
	OK_EQUAL(orig_errno, ENOENT, "read_from_file(): errno is ENOENT");
	if (orig_errno != ENOENT) {
		lst_diag("errno was %d (%s)", /* gncov */
		         orig_errno, strerror(orig_errno));
	}
}

                              /*** rcfile.c ***/

/*
 * chk_rr_memb() - Used by chk_rr() and is created to avoid unnecessary 
 * duplication and make it easy to add new rc file keywords. Verifies that 
 * `got` (the keyword value delivered by read_rcfile()) is equal to the 
 * expected value `exp`. `name` is the keyword, and `desc` is the short test 
 * description specified in test_read_rcfile(). Returns nothing.
 */

static void chk_rr_memb(const char *file, const int linenum, const char *got,
                        const char *exp, const char *name, const char *desc)
{
	int res;

	assert(name);
	assert(desc);
	assert(*desc);

	if (!exp)
		return;

	res = got == exp || (got && exp && !strcmp(got, exp));
	OK_TRUE_L(res, file, linenum, "%s (%s)", desc, name);
	print_gotexp(got, exp);
}

/*
 * chk_rr() - Used by test_read_rcfile(). Verifies that read_rcfile() parses 
 * the contents of an rc file correctly. The contents of the rc file is stored 
 * in `contents`, and the result must be identical to the values in `exp`. 
 * `desc` is a short description of the test. Returns nothing.
 */

static void chk_rr(const char *file, const int linenum, const char *contents,
                   struct Rc *exp, const char *desc)
{
	struct Rc got;

	assert(contents);
	assert(exp);
	assert(desc);
	assert(*desc);

	lst_diag("%s", desc);
	init_rc(&got);
	if (OK_NOTNULL_L(create_file(rcfile, contents), file, linenum,
	                 "Create rc file")) {
		failed_ok("create_file()"); /* gncov */
		return; /* gncov */
	}
	if (OK_SUCCESS_L(read_rcfile(rcfile, &got), file, linenum, "Read rc file")) {
		failed_ok("read_rcfile()"); /* gncov */
		goto remove_file; /* gncov */
	}

	chk_rr_memb(file, linenum, got.hostname, exp->hostname, "hostname", desc);
	chk_rr_memb(file, linenum, got.macaddr, exp->macaddr, "macaddr", desc);

	free_rc(&got);

remove_file:
	if (OK_SUCCESS_L(remove(rcfile), file, linenum, "Delete rc file"))
		failed_ok("remove()"); /* gncov */
}

/*
 * chk_rr_im() - "Check read_rcfile() with invalid MAC." Used by 
 * test_read_rcfile(). Creates an rc file with an invalid MAC address, stored 
 * in `mac` and verifies that the return value, `got.hostname`, stdout, and 
 * stderr is correct. `desc` is a short description of the test. Returns 
 * nothing.
 */

static void chk_rr_im(const char *file, const int linenum, const char *mac,
                      enum rr_msgs errval, const char *desc)
{
	struct Rc got;
	char *contents, *exp_stderr = NULL, *orig_progname = progname;
	int res;
	const char *err_msgs[] = {
		[RR_ILLEGAL_CHARS] = "MAC address contains illegal characters,"
		                     " can only contain hex digits",
		[RR_MULTICAST ] = "MAC address doesn't follow RFC 4122,"
		                  " multicast bit not set",
		[RR_WRONG_LENGTH] = "Wrong MAC address length, must be exactly"
		                    " 12 hex digits"
	};
	const char *s;

	assert(mac);
	assert(desc);
	assert(*desc);

	lst_diag("%s", desc);
	init_rc(&got);
	contents = lst_allocstr("macaddr = %s\n", mac);
	if (!contents) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	if (OK_NOTNULL_L(create_file(rcfile, contents), file, linenum,
	                 "Create rc file")) {
		failed_ok("create_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	s = "Read rc file";
	if (lst_init_output_files()) {
		lst_restore_output_files(); /* gncov */
		failed_ok("lst_init_output_files()"); /* gncov */
		goto cleanup; /* gncov */
	}
	progname = lst_execname;
	res = read_rcfile(rcfile, &got);
	progname = orig_progname;
	lst_restore_output_files();
	OK_EQUAL_L(res, 1, file, linenum, "%s (retval)", s);
	OK_NULL_L(got.macaddr, file, linenum, "%s (macaddr)", s);
	exp_stderr = lst_allocstr("%s: %s\n", lst_execname, err_msgs[errval]);
	if (!exp_stderr) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	verify_output_files_func(file, linenum, desc, "", exp_stderr);
	print_gotexp(got.macaddr, NULL);

cleanup:
	free(exp_stderr);
	free_rc(&got);
	free(contents);
	cleanup_tempdir(file, linenum);
}

/*
 * test_read_rcfile() - Tests the read_rcfile() function. Returns nothing.
 */

static void test_read_rcfile(void)
{
	lst_diag("Test read_rcfile()");

#define MAC  "a1a1e513f90b"
#define sr  &(struct Rc)

#define chk_rr(contents, exp, desc)  \
        chk_rr(__FILE__, __LINE__, (contents), (exp), (desc))

	chk_rr("hostname = abc\n", sr{ .hostname = "abc" }, "hostname = abc");
	chk_rr("hostname=abc\n", sr{ .hostname = "abc" }, "hostname=abc");
	chk_rr("macaddr=" MAC, sr{ .macaddr = MAC }, "hostname=" MAC
	       ", no \\n");
	chk_rr("hostname = abc\nmacaddr=" MAC "\n",
	       (sr{ .hostname = "abc", .macaddr = MAC }),
	       "hostname and macaddr, all is good");
	chk_rr("macaddr=A1A1E513F90B\n", (sr{ .macaddr = MAC }),
	       "MAC address is upper case");
	chk_rr("   macaddr     =       " MAC "      \n",
	       (sr{ .macaddr = MAC }), "macaddr with surrounding spaces");
	chk_rr("macaddr =\n", (sr{ .macaddr = NULL }),
	       "macaddr with no value, that's OK");
	chk_rr("macaddr =   \n", (sr{ .macaddr = NULL }),
	       "macaddr with no value, but with trailing spaces");
	chk_rr("macaddr: " MAC "\n", (sr{ .macaddr = NULL }),
	       "macaddr with colon instead of equal sign");

#undef chk_rr

	lst_diag("Invalid MAC address in the rc file");

#define chk_rr_im(mac, errval, desc)  \
        chk_rr_im(__FILE__, __LINE__, (mac), (errval), (desc))

	chk_rr_im("10460a166a4d", RR_MULTICAST,
	          "rc file with invalid macaddr, doesn't follow the RFC");
	chk_rr_im("1b460a166a4", RR_WRONG_LENGTH,
	          "rc file with invalid macaddr, one digit too short");
	chk_rr_im(MAC "a", RR_WRONG_LENGTH,
	          "rc file with invalid macaddr, one digit too long");
	chk_rr_im(MAC "y", RR_WRONG_LENGTH,
	          "rc file with invalid macaddr, extra invalid character");
	chk_rr_im("iiiiiiiiiiii", RR_ILLEGAL_CHARS,
	          "rc file with invalid macaddr, correct length, invalid hex"
	          " digits");
	chk_rr_im("invalid", RR_ILLEGAL_CHARS,
	          "rc file with invalid macaddr, not a hex number at all");
	chk_rr_im("'" MAC "'", RR_ILLEGAL_CHARS,
	          "rc file with valid macaddr, but it's inside ''");
	chk_rr_im("\"" MAC "\"", RR_ILLEGAL_CHARS,
	          "rc file with valid macaddr, but it's inside \"\"");

#undef chk_rr_im

#undef MAC
#undef sr
}

/******************************************************************************
            Test the executable file, no temporary directory needed
******************************************************************************/

                             /*** --valgrind ***/

/*
 * test_valgrind_option() - Tests the --valgrind command line option. Returns 
 * nothing.
 */

static void test_valgrind_option(void)
{
	struct Options o = opt_struct();
	struct lst_streams ss;

	lst_diag("Test --valgrind");

	if (o.valgrind) {
		lst_use_valgrind = false; /* gncov */
		lst_streams_init(&ss); /* gncov */
		lst_streams_exec(&ss, chp{ "valgrind", /* gncov */
		                           "--version", NULL });
		if (!strstr(ss.out.buf, "valgrind-")) { /* gncov */
			OK_ERROR("Valgrind is not installed," /* gncov */
			         " disabling Valgrind checks");
			lst_use_valgrind = false; /* gncov */
		} else {
			OK_SUCCESS(0, "Valgrind is installed"); /* gncov */
			lst_use_valgrind = true; /* gncov */
		}
		lst_streams_free(&ss); /* gncov */
	}

	sc((chp{ lst_execname, "--valgrind", "-h", NULL }),
	   "Show this",
	   "",
	   EXIT_SUCCESS,
	   "--valgrind -h");
}

                          /*** Standard options ***/

/*
 * test_standard_options() - Tests the various generic options available in 
 * most programs. Returns nothing.
 */

static void test_standard_options(void)
{
	char *s;

	lst_diag("Test standard options");

	lst_diag("Test -h/--help");
	sc((chp{ lst_execname, "-h", NULL }),
	   "  Show this help",
	   "",
	   EXIT_SUCCESS,
	   "-h");
	sc((chp{ lst_execname, "--help", NULL }),
	   "  Show this help",
	   "",
	   EXIT_SUCCESS,
	   "--help");

	lst_diag("Test -v/--verbose");
	sc((chp{ lst_execname, "-h", "--verbose", NULL }),
	   "  Show this help",
	   "",
	   EXIT_SUCCESS,
	   "-hv: Help text is displayed");
	sc((chp{ lst_execname, "-hv", NULL }),
	   EXEC_VERSION,
	   "",
	   EXIT_SUCCESS,
	   "-hv: Version number is printed along with the help text");
	sc((chp{ lst_execname, "-vvv", "--verbose", "--help", NULL }),
	   "  Show this help",
	   EXECSTR ": main(): Using verbose level 4\n",
	   EXIT_SUCCESS,
	   "-vvv --verbose: Using correct verbose level");
	sc((chp{ lst_execname, "-vvvvq", "-v", "--verbose", "--help", NULL }),
	   "  Show this help",
	   EXECSTR ": main(): Using verbose level 5\n",
	   EXIT_SUCCESS,
	   "--verbose: One -q reduces the verbosity level");

	lst_diag("Test --version");
	s = lst_allocstr("%s %s (%s)\n",
	                 lst_execname, EXEC_VERSION, EXEC_DATE);
	if (s) {
		sc((chp{ lst_execname, "--version", NULL }),
		   s,
		   "",
		   EXIT_SUCCESS,
		   "--version");
		free(s);
	} else {
		failed_ok("lst_allocstr()"); /* gncov */
	}
	tc((chp{ lst_execname, "--version", "-q", NULL }),
	   EXEC_VERSION "\n",
	   "",
	   EXIT_SUCCESS,
	   "--version with -q shows only the version number");

	lst_diag("Test --license");
	rc((chp{ lst_execname, "--license", NULL }),
	   "GNU General Public License.*either version 2 of the License",
	   "^$",
	   EXIT_SUCCESS,
	   "--license: It's version 2 of the GPL");

	lst_diag("Unknown option");
	sc((chp{ lst_execname, "--gurgle", NULL }),
	   "",
	   OPTION_ERROR_STR,
	   EXIT_FAILURE,
	   "Unknown option: \"Option error\" message is printed");
}

                  /*** Invalid hostname in ENV_HOSTNAME ***/

/*
 * chk_ihv() - Used by test_invalid_hostname_var(). Sets the environment 
 * variable defined by ENV_HOSTNAME to the value in `val` and executes the 
 * program. `desc` is a short test description. Returns nothing.
 */

static void chk_ihv(const char *file, const int linenum, const char *val,
                    const char *desc)
{
	char *exp_stderr;
	int res;

	exp_stderr = lst_allocstr("%s: Got invalid hostname: \"%s\"\n",
	                          lst_execname, val);
	if (!exp_stderr) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	res = OK_SUCCESS_L(setenv(ENV_HOSTNAME, val, 1), file, linenum,
	                   "Set the %s variable", ENV_HOSTNAME);
	if (res) {
		failed_ok("setenv()"); /* gncov */
		return; /* gncov */
	}
	tc_func(file, linenum, (chp{ lst_execname, NULL }),
	        "",
	        exp_stderr,
	        EXIT_FAILURE,
	        "%s %s", ENV_HOSTNAME, desc);
	free(exp_stderr);
}

/*
 * test_invalid_hostname_var() - Tests invalid values in the environment 
 * variable defined in ENV_HOSTNAME. Returns nothing.
 */

static void test_invalid_hostname_var(void)
{
	char *p;

	lst_diag("Invalid value in %s", ENV_HOSTNAME);

#define chk_ihv(val, desc)  chk_ihv(__FILE__, __LINE__, (val), (desc))

	chk_ihv("", "is empty");
	chk_ihv("a;b", "contains semicolon");
	chk_ihv("a..b", "contains \"..\"");
	chk_ihv("a/b", "contains slash");
	chk_ihv("x\xf8z", "contains latin1 char");

	p = malloc(MAX_HOSTNAME_LENGTH + 2);
	if (!p) {
		failed_ok("malloc()"); /* gncov */
		return; /* gncov */
	}
	memset(p, 'a', MAX_HOSTNAME_LENGTH + 1);
	p[MAX_HOSTNAME_LENGTH + 1] = '\0';
	chk_ihv(p, "is too long");
	free(p);

#undef chk_ihv

	unset_env(ENV_HOSTNAME);
}

/******************************************************************************
              Test the executable file with a temporary directory
******************************************************************************/

                             /*** No options ***/

/*
 * test_without_options() - Tests the executable without options. Returns 
 * nothing.
 */

static void test_without_options(void)
{
	char *p = NULL, *orig_home = NULL;
	int result;
	struct Entry entry;

	lst_diag("Test without options");

	lst_diag("%s directory doesn't exist", LOGDIR_NAME);

	if (init_tempdir())
		return; /* gncov */
	OK_SUCCESS(rmdir(LST_TMPDIR "/" LOGDIR_NAME), "rmdir %s", LOGDIR_NAME);

	p = lst_allocstr("%s: %s: Could not create log file: No such file or"
	                 " directory\n", EXECSTR, logfile);
	if (!p) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	tc((chp{ lst_execname, NULL }),
	   "",
	   p,
	   EXIT_FAILURE,
	   "No options, %s directory doesn't exist", LOGDIR_NAME);
	free(p);
	p = NULL;

	lst_diag("%s directory exists", LOGDIR_NAME);

	OK_SUCCESS(result = mkdir(LST_TMPDIR "/" LOGDIR_NAME, 0777),
	           "mkdir %s/%s", LST_TMPDIR, LOGDIR_NAME);
	if (result) {
		lst_diag("Cannot create %s/ directory, skipping" /* gncov */
		         " tests: %s",
		         LOGDIR_NAME, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}

	init_xml_entry(&entry);
	uc((chp{ lst_execname, NULL }), 1, 0,
	   "No options, %s directory exists", LOGDIR_NAME);
	verify_logfile(&entry, 1, "First entry created");
	uc((chp{ lst_execname, NULL }), 1, 0, "Create second entry");
	verify_logfile(&entry, 2, "Entries are added, not replaced");
	delete_logfile();

	lst_diag("A directory exists where the log file should be");

	if (OK_SUCCESS(mkdir(logfile, 0755), "mkdir logfile")) {
		lst_diag("%s(): Cannot create directory in place" /* gncov */
		         " of log file, skipping tests: %s",
		         __func__, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	p = lst_allocstr("%s: %s: Could not open file for read+write: Is a"
	                 " directory\n", EXECSTR, logfile);
	if (!p) {
		failed_ok("lst_allocstr()"); /* gncov */
		OK_SUCCESS(rmdir(logfile), /* gncov */
		           "%s():%d: rmdir logfile",
		           __func__, __FILE__, __LINE__);
		goto cleanup; /* gncov */
	}
	tc((chp{ lst_execname, NULL }),
	   "",
	   p,
	   EXIT_FAILURE,
	   "No options, log file is blocked by a directory");
	if (OK_SUCCESS(rmdir(logfile), "rmdir logfile")) {
		lst_diag("%s(): Cannot create directory in place" /* gncov */
		         " of log file, skipping tests: %s",
		         __func__, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	free(p);
	p = NULL;

	lst_diag("No HOME environment variable");

	orig_home = mystrdup(getenv("HOME"));
	if (!orig_home) {
		failed_ok("mystrdup()"); /* gncov */
		goto cleanup; /* gncov */
	}
	if (unset_env("HOME"))
		goto cleanup; /* gncov */
	tc((chp{ lst_execname, NULL }),
	   "",
	   EXECSTR ": HOME environment variable not defined, cannot determine"
	   " name of rcfile\n"
	   EXECSTR ": $SUUID_LOGDIR and $HOME environment variables are not"
	   " defined, cannot create logdir path\n",
	   EXIT_FAILURE,
	   "No options and no HOME");
	OK_FALSE(lst_file_exists(logfile), "Log file doesn't exist");
	if (OK_SUCCESS(setenv("HOME", orig_home, 1),
	               "Restore HOME environment variable")) {
		lst_diag("%s(): Cannot restore HOME environment" /* gncov */
		         " variable: %s",
		         __func__, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}

	lst_diag("%s is defined", ENV_LOGDIR);

	if (set_env(ENV_LOGDIR, LST_TMPDIR "/" LOGDIR_NAME))
		goto cleanup; /* gncov */
	uc((chp{ lst_execname, NULL }), 1, 0, "No options, %s is defined",
	                                  ENV_LOGDIR);
	verify_logfile(&entry, 1, "Log file after use with %s", ENV_LOGDIR);
	if (unset_env(ENV_LOGDIR))
		goto cleanup; /* gncov */

cleanup:
	free(p);
	free(orig_home);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_sess_elements() - Tests that the `<sess>` elements are generated 
 * properly in the XML file. Returns nothing.
 */

static void test_sess_elements(void)
{
	struct Entry entry;

	lst_diag("Test %s environment variable", ENV_SESS);

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	lst_diag("3 UUIDs with descriptions");

	entry.sess[0].desc = "top";
	entry.sess[0].uuid = "22d2a6c4-5cba-11f0-98e7-83850402c3ce";
	entry.sess[1].desc = "middle";
	entry.sess[1].uuid = "31353646-5cba-11f0-a4c5-83850402c3ce";
	entry.sess[2].desc = "bottom";
	entry.sess[2].uuid = "3db1691c-5cba-11f0-8f93-83850402c3ce";

	if (setenv(ENV_SESS, ",top/22d2a6c4-5cba-11f0-98e7-83850402c3ce"
	                     ",middle/31353646-5cba-11f0-a4c5-83850402c3ce"
	                     ",bottom/3db1691c-5cba-11f0-8f93-83850402c3ce,",
	           1))
	        failed_ok("setenv()"); /* gncov */

	uc((chp{ lst_execname, NULL }), 1, 0, "%s with no options", ENV_SESS);
	verify_logfile(&entry, 1, "Log file after %s with no options",
	                          ENV_SESS);
	delete_logfile();

	lst_diag("2 UUIDs separated by \"abc\"");

	if (setenv(ENV_SESS, "22d2a6c4-5cba-11f0-98e7-83850402c3ce"
	                     "abc"
	                     "31353646-5cba-11f0-a4c5-83850402c3ce", 1))
		failed_ok("setenv()"); /* gncov */

	uc((chp{ lst_execname, NULL }), 1, 0,
	   "%s with 2 UUIDs, only separated by 'abc'", ENV_SESS);
	entry.sess[0].desc = NULL;
	entry.sess[1].desc = "abc";
	entry.sess[2].desc = NULL;
	entry.sess[2].uuid = NULL;
	verify_logfile(&entry, 1, "Log file after %s with 2 UUIDs separated"
	                          " with abc", ENV_SESS);

	lst_diag("%s contains no UUIDs", ENV_SESS);

	init_xml_entry(&entry);
	if (setenv(ENV_SESS, "no_uuids", 1))
		failed_ok("setenv()"); /* gncov */
	delete_logfile();

	uc((chp{ lst_execname, NULL }), 1, 0,
	    "%s contains no UUIDs", ENV_SESS);
	verify_logfile(&entry, 1, "Log file after %s with no UUIDs", ENV_SESS);

	lst_diag("Clean up after %s()", __func__);
	unset_env(ENV_SESS);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_truncated_logfile() - Contains tests for situations where the log file 
 * is truncated. Returns nothing.
 */

static void test_truncated_logfile(void)
{
	struct Entry entry;
	char *exp_stderr, *contents;
	struct stat sb;

	lst_diag("Log file is truncated");
	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	uc((chp{ lst_execname, NULL }), 1, 0,
	   "Create log file before truncate");
	verify_logfile(&entry, 1, "Log file is ok before it's truncated");

	if (stat(logfile, &sb)) {
		failed_ok("stat()"); /* gncov */
		return; /* gncov */
	}
	OK_SUCCESS(truncate(logfile,
	                    sb.st_size - (off_t)strlen("\n</suuids>")),
	                    "Truncate log file");
	exp_stderr = lst_allocstr("%s: %s: Unknown end line, adding to end of"
	                          " file\n", EXECSTR, logfile);
	if (!exp_stderr) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	tc((chp{ lst_execname, NULL }),
	   NULL,
	   exp_stderr,
	   EXIT_SUCCESS,
	   "Add to truncated log file");
	verify_logfile(&entry, 2, "Log file is ok after truncation");
	delete_logfile();

	OK_NOTNULL(create_file(logfile, NULL), "Create empty log file");
	uc((chp{ lst_execname, NULL }), 1, 0, "Add to empty log file");
	verify_logfile(&entry, 1, "Log file header was generated");
	delete_logfile();

	lst_diag("Initial log file has only 1 byte");

	OK_NOTNULL(create_file(logfile, "a"), "Create file with 1 byte");
	tc((chp{ lst_execname, NULL }),
	   NULL,
	   exp_stderr,
	   EXIT_SUCCESS,
	   "Add to log file containing 1 char");

	free(exp_stderr);

	contents = lst_read_from_file(logfile);
	if (!contents) {
		failed_ok("lst_read_from_file(logfile)"); /* gncov */
		return; /* gncov */
	}
	OK_STRNCMP(contents, "a<suuid t=\"", 11,
	           "Start of log file is as expected");
	free(contents);
	cleanup_tempdir(__FILE__, __LINE__);
}

                            /*** -c/--comment ***/

/*
 * chk_comment() - Used by test_comment_option(). Verifies that the comment 
 * `cmt` is stored in the log file as something that matches the regexp 
 * `regexp`. `desc` is a short test description. Returns nothing.
 */

static void chk_comment(const char *file, const int linenum, char *cmt,
                        char *regexp, const char *desc)
{
	struct lst_streams ss;
	char *s;
	struct Entry entry;

	assert(cmt);
	assert(regexp);
	assert(desc);
	assert(*desc);

	uc_func(file, linenum, (chp{ lst_execname, "-c", cmt, NULL }), 1, 0,
	        "%s, -c option", desc);

	lst_streams_init(&ss);
	s = lst_allocstr("%s from stdin", desc);
	if (!s) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	bb_allocstr(&ss.in, "%s", cmt);
	lst_streams_exec(&ss, chp{ lst_execname, "--comment", "-", NULL });
	if (!ss.out.buf || !ss.err.buf) {
		failed_ok("ss.out.buf or ss.err.buf is NULL," /* gncov */
		          " lst_streams_exec()");
		goto cleanup; /* gncov */
	}
	uc_check(file, linenum, "out", ss.out.buf, 1, "%s from stdin", desc);
	OK_STRCMP(ss.err.buf, "", "%s (stderr)", s);
	print_gotexp(ss.err.buf, "");
	OK_EQUAL(ss.ret, EXIT_SUCCESS, "%s (retval)", s);
	init_xml_entry(&entry);
	entry.txt = regexp;
	verify_logfile(&entry, 2, "%s (log file)", desc);
	delete_logfile_func(file, linenum);

cleanup:
	lst_streams_free(&ss);
	free(s);
}

/*
 * chk_inv_comment() - Used by test_comment_option(). `cmt` is a comment with 
 * invalid characters (for example text that's not in UTF-8), and `desc` is a 
 * short test description. Returns nothing.
 */

static void chk_inv_comment(const char *file, const int linenum, char *cmt,
                            const char *desc)
{
	struct lst_streams ss;
	char *s;

	assert(cmt);
	assert(desc);
	assert(*desc);

	s = lst_str_replace(EXECSTR ": Comment contains illegal characters or"
	                    " is not valid UTF-8\n", EXECSTR, lst_execname);
	if (!s) {
		failed_ok("lst_str_replace()"); /* gncov */
		return; /* gncov */
	}

	tc_func(file, linenum,
	        (chp{ lst_execname, "-c", cmt, NULL }),
	        "",
	        s,
	        EXIT_FAILURE,
	        "%s, -c option", desc);

	lst_streams_init(&ss);
	bb_allocstr(&ss.in, "%s", cmt);
	lst_streams_exec(&ss, chp{ lst_execname, "--comment", "-", NULL });
	if (!ss.out.buf || !ss.err.buf) {
		failed_ok("ss.out.buf or ss.err.buf is NULL," /* gncov */
		          " lst_streams_exec()");
		goto cleanup; /* gncov */
	}
	OK_STRCMP_L(ss.out.buf, "", file, linenum, "%s from stdin (stdout)", desc);
	print_gotexp(ss.out.buf, "");
	OK_STRCMP_L(ss.err.buf, s, file, linenum, "%s from stdin (stderr)", desc);
	print_gotexp(ss.err.buf, s);
	OK_EQUAL_L(ss.ret, EXIT_FAILURE, file, linenum,
	           "%s from stdin (retval)", desc);

cleanup:
	lst_streams_free(&ss);
	free(s);
}

/*
 * test_comment_option() - Tests the -c/--comment option. Returns nothing.
 */

static void test_comment_option(void)
{
	struct Entry entry;

	lst_diag("Test -c/--comment");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	uc((chp{ lst_execname, "-c", "Great test", NULL }), 1, 0,
	   "-c \"Great test\"");
	entry.txt = "Great test";
	verify_logfile(&entry, 1, "-c created 1 entry");

	entry.txt = "(Great test|Another one)";
	uc((chp{ lst_execname, "--comment", "Another one", NULL }), 1, 0,
	   "--comment");
	verify_logfile(&entry, 2, "--comment created 1 entry");
	delete_logfile();

#define chk_comment(cmt, regexp, desc)  \
        chk_comment(__FILE__, __LINE__, (cmt), (regexp), (desc))

	chk_comment("", "", "Empty comment");
	chk_comment(" Initial space", "Initial space",
	            "Comment with initial space");
	chk_comment("\nInitial newline", "Initial newline",
	            "Comment with initial newline");
	chk_comment("Trailing space ", "Trailing space",
	            "Comment with trailing space");
	chk_comment("Trailing newline\n", "Trailing newline",
	            "Comment with trailing newline");
	chk_comment("\xe0\xad\xb2", "\xe0\xad\xb2",
	            "Comment with 3-byte UTF-8 sequence");
	chk_comment("\xf0\x9d\x85\x9d", "\xf0\x9d\x85\x9d",
	            "Comment with 4-byte UTF-8 sequence");
	chk_comment("Special chars: < & > \\ \n \t end",
	            "Special chars: &lt; &amp; &gt; \\\\\\\\ \\\\n \\\\t end",
	            "Special chars: < & > \\ \\n \\t");

#undef chk_comment

	lst_diag("Invalid characters in comment");

#define chk_inv_comment(cmt, desc)  \
        chk_inv_comment(__FILE__, __LINE__, (cmt), (desc))

	chk_inv_comment("F\xf8kka \xf8pp", "Comment with latin1 chars");
	chk_inv_comment("Ctrl-d: \x04", "Reject Ctrl-d in comment");
	chk_inv_comment("\x7f", "Reject U+007F (DELETE) in comment");
	chk_inv_comment("\xc1\xbf", "Overlong UTF-8 char in comment, 2 bytes");
	chk_inv_comment("\xe0\x80\xaf",
	                "Overlong UTF-8 char in comment, 3 bytes");
	chk_inv_comment("\xf0\x80\x80\xaf",
	                "Overlong UTF-8 char in comment, 4 bytes");
	chk_inv_comment("\xed\xa0\x80",
	                "UTF-8 contains UTF-16 surrogate char U+D800");
	chk_inv_comment("\xef\xbf\xbe", "UTF-8 contains U+FFFE");
	chk_inv_comment("\xef\xbf\xbf", "UTF-8 contains U+FFFF");
	chk_inv_comment("\xf4\x90\x80\x80",
	                "UTF-8 contains U+110000, is above U+10FFFF");
	OK_FALSE(lst_file_exists(logfile),
	         "The log file doesn't exist after the invalid comments");

#undef chk_inv_comment

	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * read_long_text_from_stdin() - Reads a long string (120000 bytes, "00001 
 * 00002 [...] 19999 20000") from stdin. Returns nothing.
 */

static void read_long_text_from_stdin(void)
{
	struct Entry entry;
	char *buf, *p;
	const char *desc = "Read monster string from stdin";
	unsigned long l;
	struct lst_streams ss;

	lst_diag("Read long text (120000 bytes) from stdin");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	buf = malloc(120001);
	if (!buf) {
		failed_ok("malloc()"); /* gncov */
		return; /* gncov */
	}
	p = buf;
	for (l = 1; l <= 20000; l++) {
		snprintf(p, 7, "%05lu ", l);
		p += 6;
	}
	lst_streams_init(&ss);
	bb_allocstr(&ss.in, "%s", buf);
	OK_EQUAL(lst_streams_exec(&ss, chp{ lst_execname, "-c", "-", NULL }),
	         EXIT_SUCCESS, "%s (retval)", desc);
	free(buf);
	OK_EQUAL(count_uuids(ss.out.buf, "\n"), 1, "%s (stdout)", desc);
	OK_STRCMP(ss.err.buf, "", "%s (stderr)", desc);

	buf = lst_read_from_file(logfile);
	if (!buf) {
		failed_ok("lst_read_from_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NOTNULL(strstr(buf, "<txt>00001 00002 00003 00004 00005 "),
	           "Start of string is in the log file");
	OK_NOTNULL(strstr(buf, "10001 10002 10003 10004 10005 "),
	           "Middle of string is in the log file");
	OK_NOTNULL(strstr(buf, "19995 19996 19997 19998 19999 20000</txt>"),
	           "End of string is in the log file");

cleanup:
	free(buf);
	lst_streams_free(&ss);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * external_editor_with_vars() - Runs the external editor with the 2 
 * environment variables it checks for. `ENV_EDITOR` is set to the string in 
 * `suuid_editor`, and "EDITOR" is set to the string in `editor`. `fake` is the 
 * value of the `fake_editor` script in test_external_editor(). Returns 
 * nothing.
 */

static void external_editor_with_vars(const char *file, const int linenum,
                                      const char *suuid_editor,
                                      const char *editor, const char *fake)
{
	char *vars, *desc = NULL, *exp_stderr = NULL;
	struct Entry entry;

	assert(suuid_editor);
	assert(editor);
	assert(fake);

#define e_var(v)  (strlen(v) ? (!strcmp((v), fake) ? "fake" : "non-existing") \
                             : "empty")
	vars = lst_allocstr("%s=%s, EDITOR=%s",
	                    ENV_EDITOR, e_var(suuid_editor), e_var(editor));
	if (!vars) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}

	desc = lst_allocstr("External editor, %s", vars);
	if (!desc) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}
	lst_diag("%s", desc);

	if (suuid_editor && set_env_func(file, linenum, ENV_EDITOR, suuid_editor))
		goto cleanup; /* gncov */
	if (editor && set_env_func(file, linenum, "EDITOR", editor))
		goto cleanup; /* gncov */

	uc_func(file, linenum, (chp{ lst_execname, "-c", "--", NULL }), 1, 0, "%s",
	        desc);
	init_xml_entry(&entry);
	entry.txt = "Text from editor";
	verify_logfile_func(file, linenum, &entry, 1, "%s (Log file)", desc);

cleanup:
	if (suuid_editor)
		unset_env_func(file, linenum, ENV_EDITOR);
	if (editor)
		unset_env_func(file, linenum, "EDITOR");
	delete_logfile_func(file, linenum);
	free(exp_stderr);
	free(desc);
	free(vars);
#undef e_var
}

/*
 * external_editor_missing_vars() - Emulates a situation when the external 
 * editor can't be executed because both the `ENV_EDITOR` or "EDITOR" variables 
 * are undefined or empty. Returns nothing.
 */

static void external_editor_missing_vars(const char *file, const int linenum,
                                         const char *suuid_editor,
                                         const char *editor)
{
	char *vars, *desc = NULL, *exp_stderr = NULL;

	vars = lst_allocstr("%s=\"%s\", EDITOR=\"%s\"",
	                    ENV_EDITOR, no_null(suuid_editor),
	                    no_null(editor));
	if (!vars) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}

	lst_diag("External editor missing variables, %s", vars);
	desc = lst_allocstr("External editor fails, %s", vars);
	if (!desc) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}

	if (suuid_editor && set_env_func(file, linenum, ENV_EDITOR, suuid_editor))
		goto cleanup; /* gncov */
	if (editor && set_env_func(file, linenum, "EDITOR", editor))
		goto cleanup; /* gncov */

	exp_stderr = lst_allocstr("%s: Environment variables %s and EDITOR"
	                          " aren't defined, cannot start editor\n",
	                          EXECSTR, ENV_EDITOR);
	if (!exp_stderr) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}

	tc_func(file, linenum,
	        (chp{ lst_execname, "-c", "--", NULL }),
	        "",
	        exp_stderr,
	        EXIT_FAILURE,
	        "%s", desc);

cleanup:
	if (suuid_editor)
		unset_env_func(file, linenum, ENV_EDITOR);
	if (editor)
		unset_env_func(file, linenum, "EDITOR");
	free(exp_stderr);
	free(desc);
	free(vars);
}

/*
 * test_external_editor() - Tests the use of an external editor when the 
 * argument to -c/--comment is "--". Returns nothing.
 */

static void test_external_editor(void)
{
	const char *p, *fake_editor = LST_TMPDIR "/fake-editor",
	           *nonexisting = LST_TMPDIR "/non-existing";
	int i;

	lst_diag("Test external editor");

	if (init_tempdir())
		return; /* gncov */

	OK_NOTNULL(p = create_file(fake_editor,
	                           "#!/bin/sh\n"
	                           "\n"
	                           "echo Text from editor >\"$1\"\n"),
	           "Create %s", fake_editor);
	if (!p) {
		lst_diag("%s: Cannot create file: %s", /* gncov */
		         fake_editor, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	OK_SUCCESS(i = chmod(fake_editor, 0755),
	           "Make %s executable", fake_editor);
	if (i) {
		lst_diag("%s: Cannot make file executable: %s", /* gncov */
		         fake_editor, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}

	if (unset_env(ENV_EDITOR))
		goto cleanup; /* gncov */
	if (unset_env("EDITOR"))
		goto cleanup; /* gncov */

#define external_editor_with_vars(suuid_editor, editor, fake)  \
        external_editor_with_vars(__FILE__, __LINE__, (suuid_editor), \
                                  (editor), (fake))

	external_editor_with_vars("", fake_editor, fake_editor);
	external_editor_with_vars(fake_editor, "", fake_editor);
	external_editor_with_vars(fake_editor, fake_editor, fake_editor);
	external_editor_with_vars(fake_editor, nonexisting, fake_editor);
#undef external_editor_with_vars

#define external_editor_missing_vars(suuid_editor, editor)  \
        external_editor_missing_vars(__FILE__, __LINE__, (suuid_editor), \
                                     (editor))

	external_editor_missing_vars("", "");
	external_editor_missing_vars("", NULL);
	external_editor_missing_vars(NULL, "");
	external_editor_missing_vars(NULL, NULL);
#undef external_editor_missing_vars

cleanup:
	if (lst_file_exists(fake_editor)) {
		i = remove(fake_editor);
		OK_SUCCESS(i, "Delete fake editor script");
		if (i)
			diag_errno(); /* gncov */
	}
	unset_env(ENV_EDITOR);
	unset_env("EDITOR");
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_unreadable_editor_file() - Simulates a situation when the external 
 * editor saves a file with wrong permissions, making it unreadable. Returns 
 * nothing.
 */

static void test_unreadable_editor_file(void)
{
	const char *p, *fake_editor = LST_TMPDIR "/fake-editor", *desc;
	char *errdup = NULL, *tempfile = NULL, *colon;
	int i;
	struct lst_streams ss;
	size_t err_offs;

	desc = "The editor saves an unreadable file";

	if (lst_is_root()) {
		lst_diag("%s # SKIP Running as root", desc); /* gncov */
		return; /* gncov */
	}

	lst_diag("%s", desc);

	if (init_tempdir())
		return; /* gncov */

	lst_streams_init(&ss);
	OK_NOTNULL(p = create_file(fake_editor,
	                           "#!/bin/sh\n"
	                           "\n"
	                           "echo Text from editor >\"$1\"\n"
	                           "chmod 000 \"$1\""),
	           "Create %s, makes the saved file unreadable", fake_editor);
	if (!p) {
		failed_ok("create_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_SUCCESS(i = chmod(fake_editor, 0755),
	           "%s(): Make %s executable", __func__, fake_editor);
	if (i) {
		lst_diag("%s(): %s: Cannot make file executable:" /* gncov */
		         " %s",
		         __func__, fake_editor, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	if (set_env(ENV_EDITOR, fake_editor))
		goto cleanup; /* gncov */

	desc = "\"--comment --\" with unreadable file";
	lst_streams_exec(&ss, chp{ lst_execname, "--comment", "--", NULL });
	OK_STRCMP(ss.out.buf, "", "%s (stdout)", desc);
	print_gotexp(ss.out.buf, "");
	OK_NOTNULL(strstr(ss.err.buf,
	           ": Cannot read comment from file: Permission denied\n"),
	           "%s (stderr)", desc);
	OK_EQUAL(ss.ret, EXIT_FAILURE, "%s (retval)", desc);
	OK_FALSE(lst_file_exists(logfile),
	         "Log file doesn't exist after unreadable file");
	errdup = mystrdup(ss.err.buf);
	if (!errdup) {
		failed_ok("mystrdup()"); /* gncov */
		goto cleanup; /* gncov */
	}
	err_offs = strlen(lst_execname) + strlen(": ");
	if (strlen(errdup) <= err_offs) {
		OK_ERROR("%s(): stderr is too short to contain" /* gncov */
		         " tempfile name", __func__);
		goto cleanup; /* gncov */
	}
	tempfile = errdup + err_offs;
	colon = strstr(tempfile, ": ");
	if (!colon) {
		OK_ERROR("Didn't find colon after tempfile name" /* gncov */
		         " in stderr");
		goto cleanup; /* gncov */
	}
	*colon = '\0';
	OK_TRUE(lst_file_exists(tempfile), "%s(): Tempfile exists", __func__);

cleanup:
	lst_streams_free(&ss);
	if (lst_file_exists(fake_editor)) {
		i = remove(fake_editor);
		OK_SUCCESS(i, "%s(): Delete fake editor script", __func__);
		if (i)
			diag_errno(); /* gncov */
	}
	if (tempfile && lst_file_exists(tempfile)) {
		OK_SUCCESS(i = chmod(tempfile, 0555),
		           "Make tempfile writable");
		if (i)
			failed_ok("chmod()"); /* gncov */
		if (OK_SUCCESS(remove(tempfile),
		               "%s(): Delete tempfile", __func__)) {
			lst_diag("%s: Cannot remove file: %s", /* gncov */
			         tempfile, strerror(errno)); /* gncov */
		}
	}
	free(errdup);
	unset_env(ENV_EDITOR);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_nonexisting_editor() - Tests the behavior when the external editor 
 * doesn't exist. Returns nothing.
 */

static void test_nonexisting_editor(void)
{
	struct lst_streams ss;
	const char *desc = "External editor not found",
	           *searchstr = "File contents is stored in temporary file ";
	char *tempfile, *p;

	lst_diag("Non-existing editor");
	if (init_tempdir())
		return; /* gncov */

	lst_streams_init(&ss);
	if (unset_env(ENV_EDITOR))
		goto cleanup; /* gncov */
	if (set_env("EDITOR", LST_TMPDIR "/doesnt-exist"))
		goto cleanup; /* gncov */

	lst_streams_exec(&ss, chp{ lst_execname, "-c", "--", NULL });
	OK_STRCMP(ss.out.buf, "", "%s (stdout)", desc);
	print_gotexp(ss.out.buf, "");
	OK_NOTNULL(tempfile = strstr(ss.err.buf, searchstr),
	           "%s (stderr)", desc);
	OK_EQUAL(ss.ret, EXIT_FAILURE, "%s (retval)", desc);
	if (!tempfile)
		goto cleanup; /* gncov */
	tempfile += strlen(searchstr);
	p = strstr(tempfile, "\n");
	if (!p) {
		OK_ERROR("%s(): Newline not found in tempfile" /* gncov */
		         " string", __func__);
		goto cleanup; /* gncov */
	}
	*p = '\0';
	OK_TRUE(lst_file_exists(tempfile), "Tempfile from editor exists");
	OK_SUCCESS(remove(tempfile), "Delete tempfile from editor");

cleanup:
	lst_streams_free(&ss);
	cleanup_tempdir(__FILE__, __LINE__);
}

                             /*** -n/--count ***/

/*
 * test_count_option() - Tests the -n/--count option. Returns nothing.
 */

static void test_count_option(void)
{
	struct Entry entry;

	lst_diag("Test -n/--count");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	uc((chp{ lst_execname, "-n", "10", NULL }), 10, 0, "-n 10");
	verify_logfile(&entry, 10, "-n created 10 entries");

	uc((chp{ lst_execname, "--count", "20", NULL }), 20, 0, "--count 20");
	verify_logfile(&entry, 30, "--count created 20 entries");

	tc((chp{ lst_execname, "-n", "y", NULL }),
	   "",
	   EXECSTR ": Error in -n/--count argument\n"
	   OPTION_ERROR_STR,
	   EXIT_FAILURE,
	   "-n with invalid argument");

	tc((chp{ lst_execname, "--count", "", NULL }),
	   "",
	   EXECSTR ": Error in -n/--count argument\n"
	   OPTION_ERROR_STR,
	   EXIT_FAILURE,
	   "--count with empty argument");

	cleanup_tempdir(__FILE__, __LINE__);
}

                             /*** -l/--logdir ***/

/*
 * test_logdir_option() - Tests the -l/--logdir option. Returns nothing.
 */

static void test_logdir_option(void)
{
	struct Entry entry;
	int result;
	char *bck_home = NULL;
	struct Rc rc;

	lst_diag("Test -l/--logdir");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	OK_SUCCESS(result = rename(LST_TMPDIR "/" LOGDIR_NAME,
	                           LST_TMPDIR "/" LOGDIR_NAME "2"),
	           "rename %s/ to %s2/", LOGDIR_NAME, LOGDIR_NAME);
	if (result) {
		OK_ERROR("Cannot rename %s/ to %s2/" /* gncov */
		         " directory, skipping tests: %s",
		         LOGDIR_NAME, LOGDIR_NAME, strerror(errno));
		errno = 0; /* gncov */
		return; /* gncov */
	}

	entry.txt = "With -l/--logdir";
	uc((chp{ lst_execname, "-l", LST_TMPDIR "/" LOGDIR_NAME "2",
	         "-c", "With -l/--logdir", NULL }),
	   1, 0, "\"-l %s/%s2\"", LST_TMPDIR, LOGDIR_NAME);

	uc((chp{ lst_execname, "--logdir", LST_TMPDIR "/" LOGDIR_NAME "2",
	         "-c", "With -l/--logdir", NULL }), 1, 0,
	        "\"--logdir %s/%s2\"", LST_TMPDIR, LOGDIR_NAME);

	OK_SUCCESS(result = rename(LST_TMPDIR "/" LOGDIR_NAME "2",
	                           LST_TMPDIR "/" LOGDIR_NAME),
	           "Rename %s2/ back to %s/", LOGDIR_NAME, LOGDIR_NAME);
	if (result) {
		OK_ERROR("Cannot rename %s2/ to %s/: %s", /* gncov */
		         LOGDIR_NAME, LOGDIR_NAME, strerror(errno));
		errno = 0; /* gncov */
		return; /* gncov */
	}

	verify_logfile(&entry, 2,
	               "Log file, \"-l %s/%s2\"", LST_TMPDIR, LOGDIR_NAME);
	delete_logfile();

	tc((chp{ lst_execname, "--logdir", "", NULL }),
	   "",
	   EXECSTR ": -l/--logdir argument cannot be empty\n"
	   OPTION_ERROR_STR,
	   EXIT_FAILURE,
	   "Empty argument to --logdir");

	lst_diag("No HOME envvar, but -l is used");
	OK_NOTNULL(getenv("HOME"), "getenv(\"HOME\") doesn't return NULL");
	bck_home = mystrdup(getenv("HOME"));
	if (!bck_home) {
		failed_ok("mystrdup()"); /* gncov */
		goto cleanup; /* gncov */
	}
	unset_env("HOME");

	tc((chp{ lst_execname, "-l", LST_TMPDIR "/" LOGDIR_NAME, NULL }),
	   NULL,
	   EXECSTR ": HOME environment variable not defined, cannot determine"
	   " name of rcfile\n",
	   EXIT_SUCCESS,
	   "-l is used with undefined HOME");

	if (OK_SUCCESS(setenv("HOME", bck_home, 1), "Restore HOME envvar")) {
		failed_ok("setenv()"); /* gncov */
		goto cleanup; /* gncov */
	}
	init_rc(&rc);
	entry.host = get_hostname(&rc);
	entry.txt = NULL;
	if (!entry.host)
		failed_ok("get_hostname()"); /* gncov */
	else
		verify_logfile(&entry, 1, "Log file after -l without HOME");

cleanup:
	free(bck_home);
	cleanup_tempdir(__FILE__, __LINE__);
}

                           /*** -m/--random-mac ***/

/*
 * chk_unique_macs() - Checks that all `num` newline-separated UUID strings in 
 * the string `s` have unique or identical MAC addresses.
 *
 * `mode`:
 * - CHECK_UNIQUE: Check that all MAC addresses are unique.
 * - CHECK_EQUAL: Check that all MAC addresses are identical.
 *
 * Returns:
 * - 0 if the condition is met
 * - 1 if the condition is not met
 * - -1 on error (`s` is NULL)
 */

int chk_unique_macs(const char *s, unsigned int num, enum cum_mode mode)
{
	char macs[num][13];
	unsigned int count = 0;
	const char *line_start = s;

	assert(s);

	if (!s)
		return -1; /* gncov */

	if (!num)
		return 0; /* gncov */

	while (*line_start && count < num) {
		const char *line_end = strchr(line_start, '\n');
		size_t line_len = line_end ? (size_t)(line_end - line_start)
		                           : strlen(line_start);

		/* Extract last 12 characters as MAC string */
		const char *mac_start = line_start + line_len - 12;

		/* Copy MAC substring */
		memcpy(macs[count], mac_start, 12);
		macs[count][12] = '\0';

		if (mode == CHECK_UNIQUE) {
			unsigned int i;

			/* Check for duplicates among previous MACs */
			for (i = 0; i < count; i++) {
				if (strcmp(macs[count], macs[i]) == 0) {
					/* Duplicate found */
					return 1; /* gncov */
				}
			}
		} else {
			/* Check if current MAC differs from first MAC */
			if (count > 0 /* gncov */
			    && strcmp(macs[count], macs[0]) != 0) { /* gncov */
				/* Difference found */
				return 1; /* gncov */
			}
		}

		count++;
		if (!line_end)
			break; /* gncov */
		line_start = line_end + 1;
	}

	return 0;
}

/*
 * test_unique_macs() - Verifies that -m/--random-mac creates unique MAC 
 * addresses. Returns nothing.
 */

static void test_unique_macs(void)
{
	struct lst_streams ss;
	struct Options opt = opt_struct();
	unsigned int num = 100;
	char *num_s;

	num_s = lst_allocstr("%u", num);
	if (!num_s) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}

	lst_streams_init(&ss);
	lst_streams_exec(&ss, chp{ lst_execname, "-m", "-n", num_s, NULL });

	if (opt.verbose >= 1) {
		lst_diag("ss.out.buf = \"%s\"", /* gncov */
		         no_null(ss.out.buf)); /* gncov */
		lst_diag("ss.err.buf = \"%s\"", /* gncov */
		         no_null(ss.err.buf)); /* gncov */
		lst_diag("ss.ret = \"%d\"", ss.ret); /* gncov */
	}

	OK_SUCCESS(chk_unique_macs(ss.out.buf, num, CHECK_UNIQUE),
	           "-m -n %u, all MAC addresses are unique", num);

	lst_streams_free(&ss);
	free(num_s);
}

/*
 * test_random_mac_option() - Tests the -m/--random-mac option. Returns 
 * nothing.
 */

static void test_random_mac_option(void)
{
	struct Entry entry;
	int result;
	struct Rc rc;
	char *s = NULL;

	lst_diag("Test -m/--random-mac");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	init_rc(&rc);
	rc.hostname = HNAME;
	rc.macaddr = "897feb323faa";

	OK_SUCCESS(result = create_rcfile(rcfile, &rc),
	           "%s(): Create rcfile", __func__);
	if (result) {
		lst_diag("%s(): Cannot create rcfile \"%s\"," /* gncov */
		         " skipping tests: %s",
		         __func__, rcfile, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return; /* gncov */
	}

	uc((chp{ lst_execname, NULL }), 1, 0, "Use macaddr from the rc file");
	s = lst_read_from_file(logfile);
	if (!s) {
		failed_ok("lst_read_from_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NOTNULL(strstr(s, rc.macaddr), "rc.macaddr exists in the log file");
	free(s);
	s = NULL;
	delete_logfile();

	uc((chp{ lst_execname, "-m", NULL }), 1, 0, "Use \"-m\"");
	s = lst_read_from_file(logfile);
	if (!s) {
		failed_ok("lst_read_from_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NULL(strstr(s, rc.macaddr),
	        "rc.macaddr doesn't exist in the log file after -m");
	free(s);
	s = NULL;
	delete_logfile();

	uc((chp{ lst_execname, "--random-mac", NULL }), 1, 0,
	   "Use \"--random-mac\"");
	s = lst_read_from_file(logfile);
	if (!s) {
		failed_ok("lst_read_from_file()"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NULL(strstr(s, rc.macaddr),
	        "rc.macaddr doesn't exist in the log file after --random-mac");
	free(s);
	s = NULL;

	test_unique_macs();

cleanup:
	free(s);
	cleanup_tempdir(__FILE__, __LINE__);
}

                                /*** --raw ***/

/*
 * test_raw_option() - Tests the --raw option. Returns nothing.
 */

static void test_raw_option(void)
{
	struct Entry entry;

	lst_diag("Test --raw");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	entry.txt = "Raw data";
	uc((chp{ lst_execname, "--raw", "-c", "Raw data", NULL }), 1, 0,
	   "--raw -c \"Raw data\"");
	verify_logfile(&entry, 1, "--raw with plain text has no surrounding"
	                          " spaces");
	delete_logfile();

	entry.txt = " <dingle><dangle>bær</dangle></dingle> ";
	uc((chp{ lst_execname, "--raw", "-c",
	         "<dingle><dangle>bær</dangle></dingle>", NULL }),
	   1, 0, "--raw -c \"<dingle><dangle>bær</dangle></dingle>\"");
	verify_logfile(&entry, 1, "XML with --raw gets surrounding spaces");
	delete_logfile();

	entry.txt = "abc<raw>Raw data</raw>def";
	uc((chp{ lst_execname, "--raw", "-c", "abc<raw>Raw data</raw>def",
	         NULL }),
	   1, 0, "--raw -c \"abc<raw>Raw data</raw>def\"");
	verify_logfile(&entry, 1, "--raw: XML with surrounding plain text gets"
	                          " no surrounding spaces");
	delete_logfile();

	cleanup_tempdir(__FILE__, __LINE__);
}

                              /*** --rcfile ***/

/*
 * test_rcfile_option() - Tests the --rcfile option. Returns nothing.
 */

static void test_rcfile_option(void)
{
	struct Entry entry;
	struct Rc rc;
	char *rc2 = LST_TMPDIR "/rc2", *s = NULL;

	lst_diag("Test --rcfile");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	init_rc(&rc);
	rc.hostname = HNAME;
	rc.macaddr = "ed604660c349";

	if (OK_SUCCESS(create_rcfile(rc2, &rc),
	               "Create rc file \"%s\"", rc2)) {
	        lst_diag("%s():%d: %s: Cannot create rc file: %s", /* gncov */
	                 __func__, __FILE__, __LINE__, rc2,
	                 strerror(errno)); /* gncov */
	        errno = 0; /* gncov */
	        goto cleanup; /* gncov */
	}

	uc((chp{ lst_execname, "--rcfile", rc2, NULL }), 1, 0,
	   "--rcfile %s", rc2);
	s = lst_read_from_file(logfile);
	if (!s) {
		failed_ok("lst_read_from_file(logfile)"); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_NOTNULL(strstr(s, rc.macaddr),
	           "The correct MAC address is in the log file");

	if (set_env(ENV_HOSTNAME, HNAME))
		goto cleanup; /* gncov */
	uc((chp{ lst_execname, "--rcfile", LST_TMPDIR "/nosuchrc", NULL }), 1,
	   0, "--rcfile %s/nosuchrc", LST_TMPDIR);
	if (unset_env(ENV_HOSTNAME))
		goto cleanup; /* gncov */
	verify_logfile(&entry, 2,
	               "Log file after missing rc file has 2 entries");

	rc.macaddr = "";
	if (OK_SUCCESS(create_rcfile(rc2, &rc),
	               "Create rc file \"%s\" with empty MAC address", rc2)) {
		lst_diag("%s():%d: %s: Cannot create rc file: %s", /* gncov */
		         __func__, __LINE__, rc2, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	uc((chp{ lst_execname, "--rcfile", rc2, NULL }), 1, 0,
	   "--rcfile %s with empty MAC address", rc2);
	verify_logfile(&entry, 3,
	               "Log file after empty MAC address in the rc file");

	if (OK_NOTNULL(create_file(rc2, "hostname = " HNAME "\nmacaddr =\n"),
	               "Create rc file \"%s\" with empty MAC address and no"
	               " terminating space character after \"=\"", rc2)) {
		lst_diag("%s():%d: %s: Cannot create rc file: %s", /* gncov */
		         __func__, __LINE__, rc2, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		goto cleanup; /* gncov */
	}
	uc((chp{ lst_execname, "--rcfile", rc2, NULL }), 1, 0,
	   "--rcfile %s with empty MAC address and no terminating space", rc2);
	verify_logfile(&entry, 4, "Log file after empty MAC address and no"
	                          " space in the rc file");
	delete_logfile();

	if (set_env(ENV_HOSTNAME, HNAME))
		goto cleanup; /* gncov */
	uc((chp{ lst_execname, "--rcfile", "", NULL }), 1, 0,
	   "Empty argument to --rcfile");
	verify_logfile(&entry, 1, "Log file after empty argument to --rcfile");

cleanup:
	unset_env(ENV_HOSTNAME);
	free(s);
	if (lst_file_exists(rc2))
		OK_SUCCESS(remove(rc2), "Delete rc file %s", rc2);
	cleanup_tempdir(__FILE__, __LINE__);
}

                              /*** -t/--tag ***/

/*
 * test_tag_option() - Tests the -t/--tag option. Returns nothing.
 */

static void test_tag_option(void)
{
	struct Entry entry;

	lst_diag("Test -t/--tag");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	entry.tag[0] = "snaddertag";

	uc((chp{ lst_execname, "-t", entry.tag[0], NULL }), 1, 0,
	   "1 single tag");
	verify_logfile(&entry, 1, "Log file after 1 single tag");

	uc((chp{ lst_execname, "--tag", "   snaddertag   ", NULL }), 1, 0,
	   "1 single tag with surrounding spaces");
	verify_logfile(&entry, 2,
	               "Log file after 1 single tag with surrounding spaces");

	delete_logfile();

	memcpy(entry.tag, chp{ "first", "second", "third", NULL },
	       sizeof(char *) * 4);

	uc((chp{ lst_execname, "-t", "first,second,third", NULL }), 1, 0,
	   "\"-t first,second,third\"");
	verify_logfile(&entry, 1, "Log file after \"-t first,second,third\"");

	uc((chp{ lst_execname, "--tag", "first,second,third", NULL }), 1, 0,
	   "\"--tag first,second,third\"");
	verify_logfile(&entry, 2,
	               "Log file after \"--tag first,second,third\"");

	uc((chp{ lst_execname, "-t", "first", "-t", "second", "--tag", "third",
	         NULL }),
	   1, 0, "\"-t first -t second --tag third\"");
	verify_logfile(&entry, 3, "Log file after \"-t first -t second --tag"
	                          " third\"");

	uc((chp{ lst_execname, "-t", "first", "--tag", "", "-t", "second",
	         "--tag", "third", NULL }),
	   1, 0, "Empty tag between first and second");
	verify_logfile(&entry, 4, "Log file after empty tag");

	uc((chp{ lst_execname, "--tag", ",,first,,,second,,,third,,,", NULL }),
	   1, 0, "Empty comma-separated tags");
	verify_logfile(&entry, 5, "Log file after empty comma-separated tags");

	uc((chp{ lst_execname, "-t", "first", "-t", "second", "-t", "third",
	         "-t", "first", "-t", "second", "-t", "third", NULL }),
	   1, 0, "Duplicated tags");
	verify_logfile(&entry, 6, "Log file after duplicated tags");

	uc((chp{ lst_execname, "--tag", "first,second,third,first,second",
	         NULL }),
	   1, 0, "Duplicated comma-separated tags");
	verify_logfile(&entry, 7,
	               "Log file after duplicated comma-separated tags");

	delete_logfile();
	init_xml_entry(&entry);
	entry.tag[0] = "Ḡṹṛḡḷḗ";

	uc((chp{ lst_execname, "--tag", "Ḡṹṛḡḷḗ", NULL }), 1, 0, "UTF-8 tag");
	verify_logfile(&entry, 1, "Log file after UTF-8 tag");

	tc((chp{ lst_execname, "-t", "schn\xfc" "ffelhund", NULL }),
	   "",
	   EXECSTR ": Tags have to be in UTF-8\n",
	   EXIT_FAILURE,
	   "Invalid UTF-8 in tag");
	verify_logfile(&entry, 1, "Log file after invalid UTF-8 in tag");

	delete_logfile();
	init_xml_entry(&entry);
	entry.tag[0] = "tag with spaces";

	uc((chp{ lst_execname, "--tag", "tag with spaces", NULL }), 1, 0,
	   "Tag with spaces");
	verify_logfile(&entry, 1, "Log file, tag with spaces");

	uc((chp{ lst_execname, "--tag", "   tag with spaces   ", NULL }), 1, 0,
	   "Tag with spaces and surrounding space");
	verify_logfile(&entry, 2,
	               "Log file, tag with spaces and surrounding space");

	delete_logfile();
	init_xml_entry(&entry);
	entry.tag[0] = "tag\\\\twith\\\\ttabs";

	uc((chp{ lst_execname, "--tag", "tag\twith\ttabs", NULL }), 1, 0,
	   "Tag with tabs");
	verify_logfile(&entry, 1, "Log file, tag with tabs");

	delete_logfile();
	init_xml_entry(&entry);
	entry.tag[0] = "tag\\\\nwith\\\\nnewlines";

	uc((chp{ lst_execname, "--tag", "tag\nwith\nnewlines", NULL }), 1, 0,
	   "Tag with newlines");
	verify_logfile(&entry, 1, "Log file, tag with newlines");

	delete_logfile();
	init_xml_entry(&entry);
	entry.tag[0] = "&lt;&amp;&gt;";

	uc((chp{ lst_execname, "--tag", "<&>", NULL }), 1, 0,
	   "Tag is \"<&>\"");
	verify_logfile(&entry, 1, "Log file, tag is \"<&>\"");

	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_too_many_tags() - Tests the -t/--tag option with too many tags. Returns 
 * nothing.
 */

static void test_too_many_tags(void)
{
	struct Entry entry;
	unsigned int i;
	size_t tag_count = MAX_TAGS + 1,
	       arrsize = 2 * tag_count + 2;
	char *arr[arrsize], *s = NULL;

	lst_diag("Too many -t/--tag options");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	for (i = 0; i < arrsize; i++)
		arr[i] = NULL;

	arr[0] = mystrdup(lst_execname);
	for (i = 0; i < tag_count; i++) {
		arr[i * 2 + 1] = mystrdup("-t");
		if (!arr[i * 2 + 1]) {
			failed_ok("mystrdup()"); /* gncov */
			goto cleanup; /* gncov */
		}

		arr[i * 2 + 2] = lst_allocstr("%u", i);
		if (!arr[i * 2 + 2]) {
			failed_ok("lst_allocstr()"); /* gncov */
			goto cleanup; /* gncov */
		}
	}

	s = lst_allocstr("%s: Maximum number of tags (%u) exceeded\n%s",
	                 EXECSTR, MAX_TAGS, OPTION_ERROR_STR);
	if (!s) {
		failed_ok("lst_allocstr()"); /* gncov */
		goto cleanup; /* gncov */
	}

	tc(arr, "", s, EXIT_FAILURE, "Too many tags");
	OK_FALSE(lst_file_exists(logfile),
	         "Log file doesn't exist after too many tags");

cleanup:
	free(s);
	for (i = 0; i < arrsize; i++)
		free(arr[i]);
	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * test_too_many_comma_tags() - Tests what happens when too many 
 * comma-separated tags (more than MAX_TAGS) are used with --tag. Returns 
 * nothing.
 */

static void test_too_many_comma_tags(void)
{
	struct Entry entry;
	size_t digits = 1, n = MAX_TAGS + 1, bufsize;
	char *buf, *p, *exp_stderr = NULL;
	unsigned int i;

	lst_diag("Too many comma-separated tags");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	while (n >= 10) {
		digits++;
		n /= 10;
	}
	bufsize = MAX_TAGS * (strlen("t") + digits + strlen(",")) + 1;
	if (bufsize < MAX_TAGS) {
		OK_ERROR("Buffer size overflow for MAX_TAGS=%u", /* gncov */
		         MAX_TAGS);
		return; /* gncov */
	}

	buf = malloc(bufsize);
	if (!buf) {
		failed_ok("malloc()"); /* gncov */
		return; /* gncov */
	}
	*buf = '\0';

	p = buf;
	for (i = 1; i <= MAX_TAGS + 1; i++) {
		p = lst_allocstr("t%u,", i);
		if (!p) {
			failed_ok("lst_allocstr()"); /* gncov */
			goto cleanup; /* gncov */
		}
		strcat(buf, p);
		free(p);
	}

	exp_stderr = lst_allocstr("%s: Maximum number of tags (%u) exceeded\n",
	                          lst_execname, MAX_TAGS);
	tc((chp{ lst_execname, "--tag", buf, NULL }),
	   "",
	   exp_stderr,
	   EXIT_FAILURE,
	   "Too many comma-separated tags");

cleanup:
	free(exp_stderr);
	free(buf);
	cleanup_tempdir(__FILE__, __LINE__);
}

                            /*** -w/--whereto ***/

/*
 * test_whereto_option() - Tests the -w/--whereto option. Returns nothing.
 */

static void test_whereto_option(void)
{
	struct Entry entry;

	lst_diag("Test -w/--whereto");

	if (init_tempdir())
		return; /* gncov */
	init_xml_entry(&entry);

	uc((chp{ lst_execname, "-w", "o", NULL }), 1, 0,
	         "\"-w o\" prints to stdout");
	uc((chp{ lst_execname, "-w", "e", NULL }), 0, 1,
	         "\"-w e\" prints to stderr");
	uc((chp{ lst_execname, "-w", "a", NULL }), 1, 1,
	         "\"-w a\" prints to stdout and stderr");
	uc((chp{ lst_execname, "-w", "oe", NULL }), 1, 1,
	         "\"-w oe\" prints to stdout and stderr");
	uc((chp{ lst_execname, "-w", "n", NULL }), 0, 0,
	         "\"-w n\" prints nothing");
	uc((chp{ lst_execname, "-w", "y", NULL }), 0, 0,
	         "\"-w y\" prints nothing");
	uc((chp{ lst_execname, "-w", "", NULL }), 0, 0,
	         "\"-w\" with empty argument prints nothing");

	verify_logfile(&entry, 7, "Log file contains the correct number of"
	                          " entries after -w/--whereto");
	cleanup_tempdir(__FILE__, __LINE__);
}

                             /*** Other tests ***/

/*
 * test_sigpipe_signal() - Tests the signal handler, i.e., what happens when it 
 * receives SIGPIPE. Returns nothing.
 */

static void test_sigpipe_signal(const char *file, const int linenum,
                                const char *args)
{
	struct Entry entry;
	char *s = NULL, *s2, *script = LST_TMPDIR "/pipefail.sh",
	     *pattern = NULL, *contents = NULL;
	struct lst_streams ss;
	bool orig_valgrind = lst_use_valgrind;
	regex_t regexp;
	int result;
	unsigned int count;

	lst_diag("Receive SIGPIPE signal, args = \"%s\"", args);

	if (init_tempdir_func(file, linenum))
		return; /* gncov */
	init_xml_entry(&entry);
	s = lst_allocstr("#!/bin/sh\n"
	                 "\n"
	                 "%s -n 1000 -vvvv %s | true\n", lst_execname, args);
	if (!s) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	OK_NOTNULL_L(create_file(script, s), file, linenum, "Create %s", script);
	OK_SUCCESS_L(chmod(script, 0755), file, linenum,
	             "Make %s executable", script);
	free(s);

	lst_streams_init(&ss);
	lst_use_valgrind = false; /* Suppress Valgrind errors from /bin/sh */
	lst_streams_exec(&ss, chp{ script, NULL });
	lst_use_valgrind = orig_valgrind;

	pattern = lst_allocstr(
	          "^"
	          "%s: main\\(\\): Using verbose level 4\n"
	          "%s: Termination signal \\(Broken pipe\\) received, aborting"
#ifdef __NetBSD__
	          ": No such file or directory" /* FIXME */
#endif
	          "\n"
	          "%s: Cannot print UUID to stdout: Broken pipe\n"
	          "%s: Generated only [0-9]+ of 1000 UUIDs\n"
	          "%s: Returning from main\\(\\) with value 1\n"
#ifdef __FreeBSD__
	          /* FIXME: Happens in FreeBSD 14.2 */
	          "(%s: Termination signal \\(Broken pipe\\) received,"
	          " aborting\n)?"
#endif
	          "$",
	          lst_execname, lst_execname, lst_execname, lst_execname,
	          lst_execname
#ifdef __FreeBSD__
	          , lst_execname
#endif
	          );
	result = regcomp(&regexp, pattern, REG_EXTENDED);
	if (result) {
		char errbuf[1024];

		regerror(result, &regexp, errbuf, sizeof(errbuf)); /* gncov */
		OK_ERROR_L(file, linenum, /* gncov */
		           "%s():%d: regcomp() failed: %s",
		           __func__, __FILE__, __LINE__, errbuf);
		regfree(&regexp); /* gncov */
		goto cleanup; /* gncov */
	}
	result = regexec(&regexp, ss.err.buf, 0, NULL, 0);
	OK_SUCCESS_L(result, file, linenum, "Pipe output to true(1) (stderr)");
	if (result) {
		lst_diag("test %d: stderr = \"%s\"", /* gncov */
		         lst_testnum, ss.err.buf);
		lst_diag("test %d: pattern = \"%s\"", /* gncov */
		         lst_testnum, pattern);
	}
	regfree(&regexp);

	s = strstr(ss.err.buf, "Generated only ");
	if (!s) {
		OK_ERROR_L(file, linenum, /* gncov */
		           "Didn't find \"Generated only \" string");
		lst_diag("ss.err.buf = \"%s\"", ss.err.buf); /* gncov */
		goto cleanup; /* gncov */
	}
	s += strlen("Generated only ");
	s2 = strchr(s, ' ');
	if (!s2) {
		OK_ERROR_L(file, linenum, /* gncov */
		           "%s(): Didn't find any space characters after the"
		           " string");
		goto cleanup; /* gncov */
	}
	*s2 = '\0';
	count = (unsigned int)atoi(s) + 1; /* FIXME, 1 off */
	OK_NOTNULL_L(contents = lst_read_from_file(logfile), file, linenum,
	             "Read contents from log file");
	if (!contents) {
		diag_errno(); /* gncov */
		goto cleanup; /* gncov */
	}
	OK_EQUAL_L(lst_count_substr(contents, "<suuid t="), count, file, linenum,
	           "The log file has the correct number of entries");
	OK_EQUAL_L(lst_count_substr(contents, "</suuids>"), 1, file, linenum,
	           "The log file has only 1 end element");
	s = "</suuid>\n</suuids>\n";
	s2 = contents + strlen(contents) - strlen(s);
	OK_STRCMP_L(s2, s, file, linenum,
	            "The end of the log file is ok after SIGPIPE");

cleanup:
	free(contents);
	free(pattern);
	lst_streams_free(&ss);
	OK_SUCCESS_L(remove(script), file, linenum, "Delete %s", script);
	cleanup_tempdir(file, linenum);
}

/*
 * chk_irh() - Used by test_invalid_rcfile_data(). "Check Invalid Rc Host 
 * name". Creates a rc file with an invalid host name specified in `hostname`, 
 * and `desc` is a short description of the host name.
 */

static void chk_irh(const char *file, const int linenum, char *hostname,
                    const char *desc)
{
	struct Rc rc;
	char *s;

	assert(hostname);
	assert(desc);
	assert(*desc);

	init_rc(&rc);

	rc.hostname = hostname;
	OK_SUCCESS_L(create_rcfile(rcfile, &rc), file, linenum,
	             "Create rc file, hostname %s", desc);

	s = lst_allocstr("%s: Got invalid hostname: \"%s\"\n",
	                 EXECSTR, hostname);
	if (!s) {
		failed_ok("lst_allocstr()"); /* gncov */
		return; /* gncov */
	}
	tc_func(file, linenum, (chp{ lst_execname, NULL }),
	        "",
	        s,
	        EXIT_FAILURE,
	        "Host name %s", desc);
	free(s);
}

/*
 * test_invalid_rcfile_data() - Tests invalid values in the rc file. Returns 
 * nothing.
 */

static void test_invalid_rcfile_data(void)
{
	struct Rc rc;
	char longbuf[MAX_HOSTNAME_LENGTH + 2];

	lst_diag("Test invalid data in the rc file");

	if (init_tempdir())
		return; /* gncov */

	init_rc(&rc);
	rc.hostname = HNAME;

	lst_diag("Invalid MAC address");

	// rc.macaddr = "b1049d19af79";

	rc.macaddr = "b1049d19af7g";
	OK_SUCCESS(create_rcfile(rcfile, &rc),
	           "Create rc file, macaddr contains 'g'");
	tc((chp{ lst_execname, NULL }),
	   "",
	   EXECSTR ": MAC address contains illegal characters, can only"
	   " contain hex digits\n",
	   EXIT_FAILURE,
	   "macaddr contains 'g'");

	rc.macaddr = "b1049d19af7";
	OK_SUCCESS(create_rcfile(rcfile, &rc),
	           "Create rc file, macaddr is too short");
	tc((chp{ lst_execname, NULL }),
	   "",
	   EXECSTR ": Wrong MAC address length, must be exactly 12 hex"
	   " digits\n",
	   EXIT_FAILURE,
	   "macaddr is too short");

	rc.macaddr = "b1049d19af790";
	OK_SUCCESS(create_rcfile(rcfile, &rc),
	           "Create rc file, macaddr is too long");
	tc((chp{ lst_execname, NULL }),
	   "",
	   EXECSTR ": Wrong MAC address length, must be exactly 12 hex"
	   " digits\n",
	   EXIT_FAILURE,
	   "macaddr is too long");

	rc.macaddr = "b0049d19af79";
	OK_SUCCESS(create_rcfile(rcfile, &rc),
	           "Create rc file, multicast bit not set");
	tc((chp{ lst_execname, NULL }),
	   "",
	   EXECSTR ": MAC address doesn't follow RFC 4122, multicast bit not"
	   " set\n",
	   EXIT_FAILURE,
	   "Multicast bit not set");

	OK_FALSE(lst_file_exists(logfile),
	         "Log file doesn't exist after invalid MAC addresses");

	lst_diag("Invalid host name");

#define chk_irh(hostname, desc)  \
        chk_irh(__FILE__, __LINE__, (hostname), (desc))

	chk_irh("", "is empty");
	chk_irh("with/slash", "contains slash");
	chk_irh("with..dots", "contains \"..\"");
	chk_irh("with space", "contains space");
	chk_irh("has\xe5", "contains latin1 char");
	chk_irh("with_ø", "contains 'ø'");
	memset(longbuf, 'a', MAX_HOSTNAME_LENGTH + 1);
	longbuf[MAX_HOSTNAME_LENGTH + 1] = '\0';
	chk_irh(longbuf, "is too long");

#undef chk_irh

	OK_FALSE(lst_file_exists(logfile),
	         "Log file doesn't exist after invalid host names");

	cleanup_tempdir(__FILE__, __LINE__);
}

/*
 * functests_with_tempdir() - Tests functions that need a temporary directory 
 * to store the output from stderr and stdout. Returns nothing.
 */

static void functests_with_tempdir(void)
{
	int result;

	lst_diag("Test functions that need a temporary directory for stdout"
	         " and stderr");
	result = mkdir(LST_TMPDIR, 0755);
	OK_SUCCESS(result, "mkdir " LST_TMPDIR " for function tests");
	if (result) {
		lst_diag("Cannot create directory \"%s\", skipping" /* gncov */
		         " tests: %s",
		         LST_TMPDIR, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return; /* gncov */
	}

	/* tests.c */
	test_create_file();

	/* suuid.c */
	test_myerror();

	/* environ.c */
	test_get_log_prefix();

	/* genuuid.c */
	test_fill_entry_struct();
	test_create_and_log_uuids();

	/* io.c */
	test_read_from_fp();
	test_read_from_file();

	/* rcfile.c */
	test_read_rcfile();

	result = rmdir(LST_TMPDIR);
	OK_SUCCESS(result, "rmdir " LST_TMPDIR " after function tests");
	if (result) {
		diag_errno(); /* gncov */
		return; /* gncov */
	}
}

/*
 * tests_with_tempdir() - Executes tests on the executable with a temporary 
 * directory. The temporary directory uses a standard name, defined in 
 * LST_TMPDIR. If the directory already exists or it's unable to create it, it 
 * aborts. Returns nothing.
 */

static void tests_with_tempdir(void)
{
	int result;

	result = mkdir(LST_TMPDIR, 0777);
	OK_SUCCESS(result, "%s(): Create temporary directory %s",
	                   __func__, LST_TMPDIR);
	if (result) {
		lst_diag("Cannot create directory \"%s\", skipping" /* gncov */
		         " tests: %s",
		         LST_TMPDIR, strerror(errno)); /* gncov */
		errno = 0; /* gncov */
		return; /* gncov */
	}

	test_without_options();
	test_sess_elements();
	test_truncated_logfile();
	test_comment_option();
	read_long_text_from_stdin();
	test_external_editor();
	test_unreadable_editor_file();
	test_nonexisting_editor();
	test_count_option();
	test_logdir_option();
	test_random_mac_option();
	test_raw_option();
	test_rcfile_option();
	test_tag_option();
	test_too_many_tags();
	test_too_many_comma_tags();
	test_whereto_option();
	test_sigpipe_signal(__FILE__, __LINE__, "");
	test_sigpipe_signal(__FILE__, __LINE__, "-w o");
	test_invalid_rcfile_data();

	if (OK_SUCCESS(rmdir(LST_TMPDIR),
	               "Delete temporary directory %s", LST_TMPDIR))
		diag_errno(); /* gncov */
}

/******************************************************************************
                        Top-level --selftest functions
******************************************************************************/

/*
 * test_functions() - Tests various functions directly. Returns nothing.
 */

static void test_functions(const struct Options *o)
{
	assert(o);

	if (!o->testfunc)
		return; /* gncov */

	/* tests.c */
	test_count_uuids();

	lst_diag("Test various routines");

	/* suuid.c */
	test_std_strerror();

	/* logfile.c */
	test_create_sess_xml();

	/* rcfile.c */
	test_has_key();

	/* sessvar.c */
	test_get_sess_info();

	/* strings.c */
	test_mystrdup();
	test_string_to_lower();

	/* uuid.c */
	test_valid_uuid();
	test_is_valid_date();
	test_uuid_date();

	functests_with_tempdir();
}

/*
 * test_executable() - Runs various tests with the executable and verifies that 
 * stdout, stderr and the return value are as expected. Returns nothing.
 */

static void test_executable(const struct Options *o)
{
	assert(o);
	if (!o->testexec)
		return; /* gncov */

	lst_diag("Test the executable");
	test_valgrind_option();
	print_version_info();
	test_standard_options();
	test_invalid_hostname_var();
	tests_with_tempdir();
	print_version_info();
}

/*
 * opt_selftest() - Runs internal testing to check that it works on the current 
 * system. Executed if --selftest is used. Returns `EXIT_FAILURE` if any tests 
 * fail. Otherwise, it returns `EXIT_SUCCESS`.
 */

int opt_selftest(char *main_execname, const struct Options *o)
{
	assert(main_execname);
	assert(*main_execname);
	assert(o);

	lst_execname = get_execname(main_execname);
	lst_diag("Running tests for %s %s (%s)",
	         lst_execname, EXEC_VERSION, EXEC_DATE);

	if (init_testvars())
		return EXIT_FAILURE; /* gncov */
	test_selftest_funcs();
	test_functions(o);
	test_executable(o);
	print_selftest_footer();
	free(lst_execname);
	free(logfile); /* Allocated in init_testvars() */

	return selftest_failcount() ? EXIT_FAILURE : EXIT_SUCCESS;
}

/* vim: set ts=8 sw=8 sts=8 noet fo+=w tw=79 fenc=UTF-8 : */
