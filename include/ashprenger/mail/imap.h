// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Everything the user needs of the IMAP client
#ifndef ASHPRENGER_MAIL_IMAP_H
#define ASHPRENGER_MAIL_IMAP_H

#include <ashprenger/mail/version.h>
#include <ashprenger/mail/core/log.h>
#include <ashprenger/mail/imap/errors.h>
#include <ashprenger/mail/imap/callbacks.h>
#include <ashprenger/mail/imap/core.h>
#include <ashprenger/mail/imap/folder_path.h>
#include <ashprenger/mail/imap/acl_rights.h>
#include <ashprenger/mail/imap/message_set.h>
#include <ashprenger/mail/imap/search_criteria.h>
#include <ashprenger/mail/imap/object.h>
#include <ashprenger/mail/imap/connection.h>
#include <ashprenger/mail/imap/command.h>
#include <ashprenger/mail/imap/object_acl.h>
#include <ashprenger/mail/imap/object_capability.h>
#include <ashprenger/mail/imap/object_enabled.h>
#include <ashprenger/mail/imap/object_flags.h>
#include <ashprenger/mail/imap/object_folder.h>
#include <ashprenger/mail/imap/object_folder_node.h>
#include <ashprenger/mail/imap/object_folder_status.h>
#include <ashprenger/mail/imap/object_found.h>
#include <ashprenger/mail/imap/object_id.h>
#include <ashprenger/mail/imap/object_message.h>
#include <ashprenger/mail/imap/object_metadata.h>
#include <ashprenger/mail/imap/object_namespaces.h>
#include <ashprenger/mail/imap/object_quota.h>
#include <ashprenger/mail/imap/object_threads.h>
#include <ashprenger/mail/imap/object_uidplus.h>
#include <ashprenger/mail/imap/object_language.h>
#include <ashprenger/mail/imap/object_convert.h>
#include <ashprenger/mail/imap/object_comparator.h>
#include <ashprenger/mail/imap/object_list_rights.h>
#include <ashprenger/mail/imap/domain.h>
#include <ashprenger/mail/imap/sync_domain.h>

#endif //ASHPRENGER_MAIL_IMAP_H
