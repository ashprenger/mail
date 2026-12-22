# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
from fake_imap_common import *


class MailboxMixin:
    def folder(self, tag, token):
        name = self.inname(token)
        if name.upper() == "INBOX":
            name = "INBOX"
        if name not in folders:
            self.send(f"{tag} NO [NONEXISTENT] No such folder")
            return None
        return folders[name]

    def list_line(self, command, folder, extended=False):
        attributes = ["\\HasChildren" if any(n.startswith(folder.name + "/") for n in folders) else "\\HasNoChildren"]
        if folder.special:
            attributes.append(folder.special)
        if extended and folder.subscribed:
            attributes.append("\\Subscribed")
        return '* %s (%s) "/" %s' % (command, " ".join(attributes), self.outname(folder.name))

    def status_values(self, folder):
        return {
            "MESSAGES": len(folder.messages), "UIDNEXT": folder.uid_next, "UIDVALIDITY": folder.uid_validity,
            "UNSEEN": sum(1 for m in folder.messages if "\\Seen" not in m.flags), "RECENT": 0,
            "SIZE": sum(len(m.raw.encode()) for m in folder.messages),
            "DELETED": sum(1 for m in folder.messages if "\\Deleted" in m.flags),
            "MAILBOXID": "(%s)" % folder.mailbox_id, "HIGHESTMODSEQ": folder.highest_modseq,
        }

    def status_line(self, folder, items):
        values = self.status_values(folder)
        return "* STATUS %s (%s)" % (self.outname(folder.name), " ".join(f"{i} {values[i]}" for i in items if i in values))

    def cmd_list(self, tag, args):
        selection = []
        if args and isinstance(args[0], list):
            selection = [a.upper() for a in args.pop(0)]
        reference, pattern = self.inname(args[0]) or "", self.inname(args[1])
        status_items = []
        metadata_entries = []
        returns = []
        if len(args) >= 4 and isinstance(args[2], str) and args[2].upper() == "RETURN" and isinstance(args[3], list):
            opts = args[3]
            i = 0
            while i < len(opts):
                tok = opts[i]
                if isinstance(tok, list):
                    i += 1
                    continue
                name = text_of(tok).upper()
                if name == "STATUS" and i + 1 < len(opts) and isinstance(opts[i + 1], list):
                    status_items = [text_of(x).upper() for x in opts[i + 1]]
                    i += 2
                elif name == "METADATA" and i + 1 < len(opts) and isinstance(opts[i + 1], list):
                    metadata_entries = [text_of(x) for x in opts[i + 1]]
                    returns.append("METADATA")
                    i += 2
                else:
                    returns.append(name)
                    i += 1
        if pattern == "":
            self.send('* LIST (\\Noselect) "/" ""')
        else:
            for folder in folders.values():
                recursive = "RECURSIVEMATCH" in selection
                matches = match_pattern(reference + pattern, folder.name)
                if recursive and not matches:
                    matches = any(match_pattern(reference + pattern, name) for name in folders if name.startswith(folder.name + "/"))
                if matches and ("SUBSCRIBED" not in selection or folder.subscribed):
                    extended = bool(selection) or bool(returns) or bool(status_items)
                    self.send(self.list_line("LIST", folder, extended))
                    if status_items:
                        self.send(self.status_line(folder, status_items))
                    if "MYRIGHTS" in returns:
                        self.send("* MYRIGHTS %s %s" % (self.outname(folder.name), folder.acl.get(USER, "")))
                    if "METADATA" in returns:
                        pairs = [(e, folder.metadata[e.lower()]) for e in metadata_entries if e.lower() in folder.metadata]
                        if pairs:
                            self.send("* METADATA %s (%s)" % (self.outname(folder.name), " ".join(f"{e} {quote(v)}" for e, v in pairs)))
        self.ok(tag, "LIST")

    def cmd_lsub(self, tag, args):
        pattern = (self.inname(args[0]) or "") + self.inname(args[1])
        for folder in folders.values():
            if folder.subscribed and match_pattern(pattern, folder.name):
                self.send(self.list_line("LSUB", folder))
        self.ok(tag, "LSUB")

    @staticmethod
    def is_date_token(token):
        if not isinstance(token, tuple):
            return False
        return re.match(r"^\d{1,2}-[A-Za-z]{3}-\d{4} \d{2}:\d{2}:\d{2} [+-]\d{4}$", token[1]) is not None

    def catenate_data(self, parts):
        out = []
        i = 0
        while i < len(parts):
            kind = text_of(parts[i]).upper() if not isinstance(parts[i], list) else ""
            if kind not in ("TEXT", "URL") or i + 1 >= len(parts):
                raise ValueError("Bad CATENATE part")
            value = text_of(parts[i + 1])
            if value is None:
                raise ValueError("Bad CATENATE value")
            if kind == "TEXT":
                out.append(value)
            else:
                base, partial = value, None
                if ";PARTIAL=" in value:
                    base, spec = value.split(";PARTIAL=", 1)
                    origin, count = spec.split(".", 1)
                    partial = (int(origin), int(count))
                if base == "http://fake/body":
                    data = "The body from a URL.\r\n"
                elif base == "http://fake/header":
                    data = "From: url@example.com\r\nSubject: URL part\r\n\r\n"
                else:
                    raise ValueError("Unknown URL")
                if partial:
                    raw = data.encode()
                    data = raw[partial[0]:partial[0] + partial[1]].decode()
                out.append(data)
            i += 2
        return "".join(out)

    def add_appended(self, target, raw, flags, annotations=None):
        msg = Message(0, "", "", "")
        try:
            parsed = BytesParser(policy=policy.default).parsebytes(raw.encode("utf-8", errors="replace"))
            msg.subject = str(parsed.get("Subject", "") or "")
            msg.sender = str(parsed.get("From", "") or "")
            if parsed.is_multipart():
                for part in parsed.walk():
                    disposition = str(part.get("Content-Disposition", "") or "")
                    if part.get_content_type() == "text/plain" and "attachment" not in disposition.lower():
                        msg.text = part.get_content()
                        break
            else:
                msg.text = parsed.get_content()
        except Exception:
            msg.text = raw
        msg.raw = raw
        msg.flags = set(flags)
        if annotations:
            for entry, attrs in annotations.items():
                msg.annotations[entry] = dict(attrs)
        return target.add(msg)

    def cmd_append(self, tag, args):
        if not args or len(args) < 2:
            self.send(f"{tag} BAD APPEND needs a folder and a message")
            return
        name = text_of(args[0])
        target = folders.get(name)
        if target is None:
            self.send(f"{tag} NO [TRYCREATE] No such folder")
            return
        rest = list(args[1:])
        appended = []
        i = 0
        while i < len(rest):
            flags = set()
            if isinstance(rest[i], list):
                flags = {text_of(x) for x in rest[i]}
                i += 1
            if i < len(rest) and self.is_date_token(rest[i]):
                i += 1
            annotations = {}
            if i < len(rest) and isinstance(rest[i], str) and rest[i].upper() == "ANNOTATION":
                i += 1
                if i >= len(rest) or not isinstance(rest[i], list):
                    self.send(f"{tag} BAD ANNOTATION needs a list")
                    return
                annotations = self.parse_annotation_store(rest[i])
                i += 1
            if i < len(rest) and isinstance(rest[i], str) and rest[i].upper() == "CATENATE":
                if i + 1 >= len(rest) or not isinstance(rest[i + 1], list):
                    self.send(f"{tag} BAD CATENATE needs a list")
                    return
                raw = self.catenate_data(rest[i + 1])
                i += 2
            elif i < len(rest):
                raw = text_of(rest[i]) or ""
                i += 1
            else:
                self.send(f"{tag} BAD APPEND needs a message")
                return
            appended.append(self.add_appended(target, raw, flags, annotations))
        if not appended:
            self.send(f"{tag} BAD APPEND needs a message")
            return
        if self.selected is target:
            self.notify(target, "* %d EXISTS" % len(target.messages))
        self.ok(tag, "APPEND", f"[APPENDUID {target.uid_validity} {self.set_text([m.uid for m in appended])}]")

    def cmd_create(self, tag, args):
        name = self.inname(args[0])
        if name.upper() == "INBOX" or name in folders:
            self.send(f"{tag} NO [ALREADYEXISTS] The folder exists")
            return
        special = None
        if len(args) > 1 and isinstance(args[1], list):
            params = args[1]
            for i, tok in enumerate(params):
                if isinstance(tok, str) and tok.upper() == "USE" and i + 1 < len(params) and isinstance(params[i + 1], list):
                    if params[i + 1]:
                        special = text_of(params[i + 1][0])
        folder = Folder(name, special)
        folders[name] = folder
        self.ok(tag, "CREATE", f"[MAILBOXID ({folder.mailbox_id})]")

    def cmd_delete(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        if folder.name == "INBOX":
            self.send(f"{tag} NO INBOX cannot be deleted")
            return
        del folders[folder.name]
        for session in sessions:
            if session.selected is folder:
                session.selected = None
        self.ok(tag, "DELETE")

    def cmd_rename(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        new = self.inname(args[1])
        if new in folders:
            self.send(f"{tag} NO [ALREADYEXISTS] The folder exists")
            return
        del folders[folder.name]
        folder.name = new
        folders[new] = folder
        self.ok(tag, "RENAME")

    def cmd_subscribe(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            folder.subscribed = True
            self.ok(tag, "SUBSCRIBE")

    def cmd_unsubscribe(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            folder.subscribed = False
            self.ok(tag, "UNSUBSCRIBE")

    def cmd_status(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        items = [i.upper() for i in args[1]]
        self.send(self.status_line(folder, items))
        self.ok(tag, "STATUS")

    def cmd_getquota(self, tag, args):
        self.send('* QUOTA "" (STORAGE 10 1000)')
        self.ok(tag, "GETQUOTA")

    def cmd_getquotaroot(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            self.send('* QUOTAROOT %s ""' % self.outname(folder.name))
            self.send('* QUOTA "" (STORAGE 10 1000)')
            self.ok(tag, "GETQUOTAROOT")

    def cmd_myrights(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            self.send("* MYRIGHTS %s %s" % (self.outname(folder.name), folder.acl[USER]))
            self.ok(tag, "MYRIGHTS")

    def cmd_getacl(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            self.send("* ACL %s %s" % (self.outname(folder.name), " ".join(f"{quote(k)} {v}" for k, v in folder.acl.items())))
            self.ok(tag, "GETACL")

    def cmd_setacl(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        who, rights = text_of(args[1]), text_of(args[2])
        old = set(folder.acl.get(who, ""))
        if rights.startswith("+"):
            old |= set(rights[1:])
        elif rights.startswith("-"):
            old -= set(rights[1:])
        else:
            old = set(rights)
        folder.acl[who] = "".join(sorted(old))
        self.ok(tag, "SETACL")

    def cmd_deleteacl(self, tag, args):
        folder = self.folder(tag, args[0])
        if folder:
            folder.acl.pop(text_of(args[1]), None)
            self.ok(tag, "DELETEACL")

    def cmd_listrights(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        account = text_of(args[1])
        self.send("* LISTRIGHTS %s %s %s %s %s" % (self.outname(folder.name), quote(account), quote("l"), quote("r"), quote("swipkxtecda")))
        self.ok(tag, "LISTRIGHTS")

    def cmd_comparator(self, tag, args):
        self.send("* COMPARATOR i;basic")
        self.ok(tag, "COMPARATOR")

    def cmd_cancelupdate(self, tag, args):
        self.send(f"{tag} OK [NOUPDATE {quote(text_of(args[0]))}] CANCELUPDATE completed")

    def cmd_setmetadata(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        items = args[1]
        for i in range(0, len(items), 2):
            value = text_of(items[i + 1])
            if value is None:
                folder.metadata.pop(text_of(items[i]).lower(), None)
            else:
                folder.metadata[text_of(items[i]).lower()] = value
        self.ok(tag, "SETMETADATA")

    def cmd_getmetadata(self, tag, args):
        folder = self.folder(tag, args[0])
        if not folder:
            return
        entries = args[-1] if isinstance(args[-1], list) else [args[-1]]
        found = [(text_of(e), folder.metadata[text_of(e).lower()]) for e in entries if text_of(e).lower() in folder.metadata]
        if found:
            self.send("* METADATA %s (%s)" % (self.outname(folder.name), " ".join(f"{e} {quote(v)}" for e, v in found)))
        self.ok(tag, "GETMETADATA")

    # ---------------------------------------------------------- the selected folder

    @staticmethod
    def flatten_tokens(tokens):
        out = []
        for token in tokens:
            if isinstance(token, list):
                out.extend(MailboxMixin.flatten_tokens(token))
            elif isinstance(token, str):
                out.append(token.upper())
        return out

    def open(self, tag, args, read_only):
        self.selected = None
        folder = self.folder(tag, args[0])
        if not folder:
            return
        params = self.flatten_tokens(args[1:])
        self.selected, self.read_only, self.pending = folder, read_only, []
        self.send("* %d EXISTS" % len(folder.messages))
        self.send("* 0 RECENT")
        self.send("* FLAGS (%s)" % " ".join(SYSTEM_FLAGS))
        self.send("* OK [PERMANENTFLAGS (%s \\*)] Flags" % " ".join(SYSTEM_FLAGS))
        self.send("* OK [UIDVALIDITY %d] UIDs" % folder.uid_validity)
        self.send("* OK [UIDNEXT %d] Next UID" % folder.uid_next)
        self.send("* OK [MAILBOXID (%s)] Mailbox" % folder.mailbox_id)
        if "CONDSTORE" in params or "QRESYNC" in params:
            self.send("* OK [HIGHESTMODSEQ %d] Modification sequence" % folder.highest_modseq)
        if "QRESYNC" in params:
            self.send("* VANISHED (EARLIER) 999:999")
        self.send(f"{tag} OK [{'READ-ONLY' if read_only else 'READ-WRITE'}] {'EXAMINE' if read_only else 'SELECT'} completed")

    def cmd_select(self, tag, args):
        self.open(tag, args, False)

    def cmd_examine(self, tag, args):
        self.open(tag, args, True)

    def need_selected(self, tag, write=False):
        if not self.selected:
            self.send(f"{tag} BAD No folder is selected")
            return False
        if write and self.read_only:
            self.send(f"{tag} NO [READ-ONLY] The folder is read-only")
            return False
        return True

    def cmd_close(self, tag, args):
        if not self.need_selected(tag):
            return
        if not self.read_only:
            self.selected.messages = [m for m in self.selected.messages if "\\Deleted" not in m.flags]
        self.selected = None
        self.send(f"{tag} OK CLOSE completed")

    def cmd_unselect(self, tag, args):
        if not self.need_selected(tag):
            return
        self.selected = None
        self.send(f"{tag} OK UNSELECT completed")

