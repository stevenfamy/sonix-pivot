#include "backuppage.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/powermenu.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/sysinfo.h"
#include "src/system/device/system.h"
#include "src/system/library/audiobookdb.h"
#include "src/system/library/backup.h"
#include "src/system/library/filetree.h"
#include "src/system/library/library.h"
#include "src/system/library/playcount.h"
#include "src/system/streaming/podcaststate.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

lv_obj_t *backuppage_screen;

static const char *card_root;
static lv_obj_t *last_label;
static lv_obj_t *restore_row;

// What was last seen on the card.
static bool restorable;
static char last_date[16];

// True while a backup is made or put back.
static bool busy;

typedef enum { JOB_LOOK, JOB_MAKE, JOB_RESTORE } job_kind_t;

typedef struct {
	job_kind_t kind;
	backup_result_t result;
	backup_result_t found;
	backup_info_t info;
} job_t;

static void show(const job_t *job) {
	restorable = job->found == BACKUP_OK;
	if (restorable) {
		char text[160], format[96], size[32];
		time_t made = (time_t)job->info.made;
		struct tm date = {0};
		// In figures: it reads the same in every language.
		localtime_r(&made, &date);
		strftime(last_date, sizeof(last_date), "%Y-%m-%d", &date);
		sysinfo_format_size(job->info.bytes, size, sizeof(size));
		metro_lower(tr("backup_last"), format, sizeof(format));
		snprintf(text, sizeof(text), format, last_date, size);
		settingsrow_set_name(last_label, text);
	} else {
		settingsrow_set_name(last_label, !gui_card_available()		   ? "sd_card_missing"
										 : job->found == BACKUP_NONE  ? "backup_none"
										 : job->found == BACKUP_NEWER ? "backup_newer"
																	   : "backup_damaged");
	}
	lv_obj_set_style_opa(restore_row, restorable ? LV_OPA_COVER : LV_OPA_40, 0);
}

static const char *trouble(const job_t *job) {
	switch (job->result) {
	case BACKUP_FULL:
		return "system_update_no_space";
	case BACKUP_NONE:
	case BACKUP_DAMAGED:
		return "backup_damaged";
	case BACKUP_NEWER:
		return "backup_newer";
	default:
		return job->kind == JOB_MAKE ? "card_write_failed" : "backup_failed";
	}
}

static void job_done(void *user) {
	job_t *job = user;
	if (job->kind == JOB_RESTORE && job->result == BACKUP_OK) {
		// The player holds much of what was replaced in memory: it reads it all
		// again from the start. The message stays until then.
		powermenu_reboot();
	}
	if (job->kind != JOB_LOOK) {
		busy = false;
		filetree_set_busy(false);
		toast_busy_end();
		if (job->result == BACKUP_OK) {
			toast_success("backup_done");
		} else {
			toast_error(trouble(job));
		}
	}
	show(job);
	free(job);
}

static void *job_main(void *arg) {
	job_t *job = arg;
	thread_be_low_priority("backup");
	if (job->kind == JOB_MAKE) {
		playcount_flush();
		podcaststate_flush();
		job->result = backup_make(card_root, sysinfo_os_version());
	} else if (job->kind == JOB_RESTORE) {
		job->result = BACKUP_FAILED;
		if (storage_card_databases_close()) {
			job->result = backup_restore(card_root);
			if (job->result != BACKUP_OK) {
				storage_card_databases_reopen();
			}
		}
	}
	job->found = backup_info(card_root, &job->info);
	if (job->result == BACKUP_DAMAGED || job->result == BACKUP_NEWER) {
		job->found = job->result; // what its list alone does not tell
	}
	// The page stays busy until the answer arrives, so it has to arrive.
	while (!gui_post(job_done, job)) {
		usleep(50 * 1000);
	}
	return NULL;
}

static bool job_start(job_kind_t kind) {
	job_t *job = calloc(1, sizeof(*job));
	pthread_t thread;
	if (!job) {
		return false;
	}
	job->kind = kind;
	if (pthread_create(&thread, NULL, job_main, job) != 0) {
		free(job);
		return false;
	}
	pthread_detach(thread);
	return true;
}

// Makes one or puts it back, with the card kept from a computer and the player
// awake until it is done, as for a job of the file manager's.
static void work_start(job_kind_t kind) {
	if (busy || filetree_busy()) {
		return;
	}
	if (library_scan_running() || audiobookdb_scan_running()) {
		toast_error("backup_scanning");
		return;
	}
	filetree_set_busy(true); // before the look at the card: see storage_export()
	if (!gui_card_available() || !storage_sd_writable()) {
		filetree_set_busy(false);
		if (gui_card_available()) {
			toast_error("card_write_failed");
		} else {
			gui_notify_no_card();
		}
		return;
	}
	if (!job_start(kind)) {
		filetree_set_busy(false);
		toast_error("backup_failed");
		return;
	}
	busy = true;
	toast_busy(kind == JOB_MAKE ? "backup_working" : "backup_restoring");
}

static void make_cb(lv_event_t *e) {
	(void)e;
	work_start(JOB_MAKE);
}

static void restore_now(void *user) {
	(void)user;
	work_start(JOB_RESTORE);
}

static void restore_cb(lv_event_t *e) {
	(void)e;
	if (busy || !restorable) {
		return;
	}
	char question[400];
	snprintf(question, sizeof(question), tr("backup_question"), last_date);
	confirm_show("backup_title", question, "backup_restore", restore_now, NULL);
}

static void add_list(lv_obj_t *parent, const char *heading, const char *list) {
	settingsrow_heading(parent, heading);
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, fonts_metro_line(), 0);
	lv_label_set_text(label, tr(list));
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	job_start(JOB_LOOK);
}

void backuppage_init(gui_config_t *cfg) {
	card_root = cfg->sd_root_path;
	backuppage_screen = lv_obj_create(NULL);
	lv_obj_add_style(backuppage_screen, &theme_style_screen, 0);

	lv_obj_t *container = settingsrow_page(backuppage_screen, cfg, "backup_title");
	settingsrow_add(container, "backup_now", &last_label, make_cb, NULL);
	restore_row = settingsrow_action(container, "backup_restore", restore_cb, NULL);
	settingsrow_line(restore_row, "backup_restore_note");
	lv_obj_set_style_opa(restore_row, LV_OPA_40, 0);

	add_list(container, "backup_in", "backup_in_list");
	add_list(container, "backup_not_in", "backup_not_in_list");

	lv_obj_add_event_cb(backuppage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(backuppage_screen);
}
