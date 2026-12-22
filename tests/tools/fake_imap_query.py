# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
from fake_imap_common import *


class QueryMixin:
    def messages_of(self, set_text, by_uid):
        folder = self.selected
        if by_uid:
            largest = folder.messages[-1].uid if folder.messages else 0
            inside = parse_set(set_text, largest)
            return [(i + 1, m) for i, m in enumerate(folder.messages) if inside(m.uid)]
        inside = parse_set(set_text, len(folder.messages))
        return [(i + 1, m) for i, m in enumerate(folder.messages) if inside(i + 1)]

    def search_key(self, tokens, number):
        """The predicate of one key; the tokens are consumed"""
        token = tokens.pop(0)
        if isinstance(token, list):
            inner = list(token)
            keys = []
            while inner:
                keys.append(self.search_key(inner, number))
            return lambda n, m: all(k(n, m) for k in keys)
        key = text_of(token).upper()
        flags = {"SEEN": "\\Seen", "ANSWERED": "\\Answered", "FLAGGED": "\\Flagged", "DELETED": "\\Deleted", "DRAFT": "\\Draft"}
        if key == "ALL":
            return lambda n, m: True
        if key in flags:
            return lambda n, m, f=flags[key]: f in m.flags
        if key.startswith("UN") and key[2:] in flags:
            return lambda n, m, f=flags[key[2:]]: f not in m.flags
        if key in ("RECENT", "NEW"):
            return lambda n, m: False
        if key == "OLD":
            return lambda n, m: True
        if key == "NOT":
            inner = self.search_key(tokens, number)
            return lambda n, m: not inner(n, m)
        if key == "OR":
            a = self.search_key(tokens, number)
            b = self.search_key(tokens, number)
            return lambda n, m: a(n, m) or b(n, m)
        if key in ("SINCE", "BEFORE", "ON", "SENTSINCE", "SENTBEFORE", "SENTON"):
            day = parse_date(text_of(tokens.pop(0)))
            test = {"SINCE": lambda d: d >= day, "BEFORE": lambda d: d < day, "ON": lambda d: d == day}[key.replace("SENT", "")]
            return lambda n, m: test(m.date.date())
        if key in ("LARGER", "SMALLER"):
            size = int(text_of(tokens.pop(0)))
            return (lambda n, m: len(m.raw.encode()) > size) if key == "LARGER" else (lambda n, m: len(m.raw.encode()) < size)
        if key in ("TEXT", "BODY", "SUBJECT", "FROM", "TO", "CC", "BCC"):
            what = text_of(tokens.pop(0)).lower()
            field = {"TEXT": lambda m: m.raw, "BODY": lambda m: m.text, "SUBJECT": lambda m: m.subject, "FROM": lambda m: m.sender,
                     "TO": lambda m: "user@example.com", "CC": lambda m: "", "BCC": lambda m: ""}[key]
            return lambda n, m: what in field(m).lower()
        if key in ("KEYWORD", "UNKEYWORD"):
            word = text_of(tokens.pop(0))
            return (lambda n, m: word in m.flags) if key == "KEYWORD" else (lambda n, m: word not in m.flags)
        if key == "UID":
            largest = self.selected.messages[-1].uid if self.selected.messages else 0
            inside = parse_set(text_of(tokens.pop(0)), largest)
            return lambda n, m: inside(m.uid)
        if key == "ANNOTATION":
            entry_pattern = text_of(tokens.pop(0))
            attr = text_of(tokens.pop(0)).lower()
            value = text_of(tokens.pop(0))
            attrs = ["value.priv", "value.shared"] if attr == "value" else [attr]
            def annotation_match(n, m, pattern=entry_pattern, wanted=value, names=attrs):
                for entry, values in m.annotations.items():
                    if self.match_annotation(pattern, entry) and any(values.get(a) == wanted for a in names):
                        return True
                return False
            return annotation_match
        if key == "MODSEQ":
            wanted = int(text_of(tokens.pop(0)))
            return lambda n, m, w=wanted: m.modseq >= w
        if key in ("OLDER", "YOUNGER"):
            seconds = int(text_of(tokens.pop(0)))
            now = datetime.datetime.now(datetime.timezone.utc)
            if key == "OLDER":
                return lambda n, m, s=seconds: (now - m.date).total_seconds() >= s
            return lambda n, m, s=seconds: (now - m.date).total_seconds() < s
        if key in ("SAVEDBEFORE", "SAVEDON", "SAVEDSINCE"):
            day = parse_date(text_of(tokens.pop(0)))
            base = key.replace("SAVED", "")
            compare = {"BEFORE": lambda d: d < day, "ON": lambda d: d == day, "SINCE": lambda d: d >= day}[base]
            return lambda n, m: compare(m.savedate.date())
        if key in ("EMAILID", "THREADID"):
            token = tokens.pop(0)
            tokens_list = token if isinstance(token, list) else [token]
            values = {text_of(t) for t in tokens_list if text_of(t) is not None}
            if key == "EMAILID":
                return lambda n, m: ("E%d" % m.uid) in values
            return lambda n, m: ("T%d" % m.uid) in values
        if key == "$":
            saved = set(self.saved)
            if self.saved_uid:
                return lambda n, m: m.uid in saved
            return lambda n, m: n in saved
        if re.fullmatch(r"[0-9*:,]+", key):
            inside = parse_set(key, number)
            return lambda n, m: inside(n)
        raise ValueError("Unknown search key " + key)

    def search(self, args):
        if args and isinstance(args[0], str) and args[0].upper() == "CHARSET":
            args = args[2:]
        tokens = list(args)
        keys = []
        while tokens:
            keys.append(self.search_key(tokens, len(self.selected.messages)))
        return [(n, m) for n, m in enumerate(self.selected.messages, 1) if all(k(n, m) for k in keys)]

    @staticmethod
    def set_text(numbers):
        """1:3,5,7:8 - the sequence-set of the sorted numbers"""
        parts = []
        for n in numbers:
            if parts and isinstance(parts[-1], list) and parts[-1][1] + 1 == n:
                parts[-1][1] = n
            else:
                parts.append([n, n])
        return ",".join(str(a) if a == b else "%d:%d" % (a, b) for a, b in parts)

    def cmd_search(self, tag, args, by_uid=False):
        if not self.need_selected(tag):
            return
        returns = []
        partial = None
        if len(args) >= 2 and isinstance(args[0], str) and args[0].upper() == "RETURN" and isinstance(args[1], list):
            opts = args[1]
            args = args[2:]
            i = 0
            while i < len(opts):
                tok = opts[i]
                if not isinstance(tok, str):
                    i += 1
                    continue
                name = tok.upper()
                if name == "PARTIAL" and i + 1 < len(opts):
                    range_text = text_of(opts[i + 1])
                    a, b = (range_text.split(":", 1) + [range_text])[:2]
                    partial = (range_text, int(a), int(b))
                    returns.append("PARTIAL")
                    i += 2
                else:
                    returns.append(name)
                    i += 1
        found = self.search(args)
        numbers = [m.uid if by_uid else n for n, m in found]
        if not returns:
            self.send("* SEARCH" + "".join(" %d" % n for n in numbers))
            self.ok(tag, "SEARCH")
            return
        if "SAVE" in returns:
            self.saved = list(numbers)
            self.saved_uid = by_uid
        parts = ['(TAG "%s")' % tag]
        if by_uid:
            parts.append("UID")
        if "MIN" in returns and numbers:
            parts += ["MIN", str(min(numbers))]
        if "MAX" in returns and numbers:
            parts += ["MAX", str(max(numbers))]
        if "COUNT" in returns:
            parts += ["COUNT", str(len(numbers))]
        if "ALL" in returns:
            parts += ["ALL", self.set_text(numbers)]
        if "PARTIAL" in returns and partial:
            range_text, first, last = partial
            slice_numbers = numbers[max(0, first - 1):last] if first >= 1 else []
            parts += ["PARTIAL", "(%s %s)" % (range_text, self.set_text(slice_numbers))]
        self.send("* ESEARCH " + " ".join(parts))
        self.ok(tag, "ESEARCH")

    def cmd_uid_search(self, tag, args):
        self.cmd_search(tag, args, True)

    def cmd_sort(self, tag, args, by_uid=False):
        if not self.need_selected(tag):
            return
        returns = []
        rest = list(args)
        if len(rest) >= 2 and isinstance(rest[0], str) and rest[0].upper() == "RETURN" and isinstance(rest[1], list):
            returns = [text_of(x).upper() for x in rest[1] if text_of(x) is not None]
            rest = rest[2:]
        if rest:
            rest = rest[1:]       # the keys
        if rest and isinstance(rest[0], str) and rest[0].upper() == "UTF-8":
            rest = rest[1:]
        found = self.search(rest)
        found.sort(key=lambda item: (item[1].date, item[1].subject))
        if returns:
            numbers = [m.uid if by_uid else n for n, m in found]
            parts = ['(TAG "%s")' % tag]
            if by_uid:
                parts.append("UID")
            if "MIN" in returns and numbers:
                parts += ["MIN", str(min(numbers))]
            if "MAX" in returns and numbers:
                parts += ["MAX", str(max(numbers))]
            if "COUNT" in returns:
                parts += ["COUNT", str(len(numbers))]
            if "ALL" in returns:
                parts += ["ALL", self.set_text(numbers)]
            self.send("* ESEARCH " + " ".join(parts))
            self.ok(tag, "ESORT")
            return
        self.send("* SORT" + "".join(" %d" % (m.uid if by_uid else n) for n, m in found))
        self.ok(tag, "SORT")

    def cmd_uid_sort(self, tag, args):
        self.cmd_sort(tag, args, True)

    def cmd_thread(self, tag, args, by_uid=False):
        if not self.need_selected(tag):
            return
        found = self.search(args[2:])
        groups = {}
        for n, m in found:
            groups.setdefault(re.sub(r"^(re:\s*)+", "", m.subject, flags=re.IGNORECASE), []).append(m.uid if by_uid else n)
        self.send("* THREAD " + "".join("(" + " ".join(str(x) for x in g) + ")" for g in groups.values()))
        self.ok(tag, "THREAD")

    def cmd_uid_thread(self, tag, args):
        self.cmd_thread(tag, args, True)

    @staticmethod
    def part_at(parsed, part_path):
        part = parsed
        if not part_path:
            return part
        for piece in part_path.split("."):
            payload = part.get_payload()
            if not isinstance(payload, list):
                return None
            try:
                index = int(piece) - 1
            except ValueError:
                return None
            if index < 0 or index >= len(payload):
                return None
            part = payload[index]
        return part

    def section_data(self, msg, section, binary=False):
        """The text of a FETCH section: '', HEADER, TEXT, MIME, HEADER.FIELDS (...), a part number"""
        raw = msg.raw
        head, sep, body = raw.partition("\r\n\r\n")
        upper = section.upper()
        parsed = None
        try:
            parsed = BytesParser(policy=policy.default).parsebytes(raw.encode("utf-8", errors="replace"))
        except Exception:
            parsed = None

        part_path = ""
        mode = upper
        fields = []
        not_mode = False
        if "HEADER.FIELDS" in upper:
            before = upper.split("HEADER.FIELDS", 1)[0].rstrip(".")
            part_path = before
            mode = "HEADER.FIELDS.NOT" if "HEADER.FIELDS.NOT" in upper else "HEADER.FIELDS"
            m = re.search(r"\(([^)]*)\)", section)
            fields = [f.strip('"').upper() for f in (m.group(1).split() if m else [])]
        elif upper.endswith(".MIME"):
            part_path = section[:-5]
            mode = "MIME"
        elif upper.endswith(".HEADER"):
            part_path = section[:-7]
            mode = "HEADER"
        elif upper.endswith(".TEXT"):
            part_path = section[:-5]
            mode = "TEXT"

        if mode == "":
            return raw
        if mode in ("HEADER", "HEADER.FIELDS", "HEADER.FIELDS.NOT", "MIME"):
            if part_path and parsed and part_path.split(".")[0].isdigit():
                part = self.part_at(parsed, part_path)
                if part is None:
                    return ""
                text = part.as_string()
                header_text = text.partition("\r\n\r\n")[0] if "\r\n\r\n" in text else text.partition("\n\n")[0]
            else:
                header_text = head
            if mode == "MIME":
                return header_text + "\r\n"
            if mode in ("HEADER.FIELDS", "HEADER.FIELDS.NOT"):
                wanted = set(fields)
                kept = []
                for line in header_text.split("\n"):
                    name = line.split(":", 1)[0].strip().upper()
                    if not name:
                        continue
                    if (name in wanted) != not_mode:
                        kept.append(line)
                return ("\n".join(kept) + "\n\n") if kept else "\r\n"
            return header_text + "\r\n\r\n"
        if mode == "TEXT":
            if part_path and parsed and part_path.split(".")[0].isdigit():
                part = self.part_at(parsed, part_path)
                if part is None:
                    return ""
                text = part.as_string()
                if "\r\n\r\n" in text:
                    return text.split("\r\n\r\n", 1)[1]
                if "\n\n" in text:
                    return text.split("\n\n", 1)[1]
                return text
            return body
        # a numeric part (or anything else): the body of the part
        if parsed is not None:
            part = self.part_at(parsed, mode)
            if part is not None:
                if binary:
                    payload = part.get_payload(decode=True)
                    if payload is not None:
                        return payload.decode("latin-1")
                if part.is_multipart():
                    return part.as_string()
                payload = part.get_payload(decode=False)
                if isinstance(payload, str):
                    return payload
        return body if mode == "" else ""

    def fetch_line(self, number, msg, items, by_uid):
        names = [i.upper() if isinstance(i, str) else i for i in items]
        if by_uid and "UID" not in names:
            names.insert(0, "UID")
        out = []
        expanded = []
        idx = 0
        while idx < len(names):
            token = names[idx]
            idx += 1
            if isinstance(token, str) and token.upper() == "ANNOTATION" and idx < len(names):
                expanded.append(("ANNOTATION", names[idx]))
                idx += 1
            else:
                expanded.append(token)
        for name in expanded:
            if isinstance(name, tuple) and name[0] == "ANNOTATION":
                out.append(self.annotation_response(msg, name[1]))
            elif name == "UID":
                out.append(f"UID {msg.uid}")
            elif name == "FLAGS":
                out.append("FLAGS (%s)" % " ".join(sorted(msg.flags)))
            elif name == "RFC822.SIZE":
                out.append(f"RFC822.SIZE {len(msg.raw.encode())}")
            elif name == "INTERNALDATE":
                out.append('INTERNALDATE "%s"' % msg.date.strftime("%d-%b-%Y %H:%M:%S +0000"))
            elif name == "ENVELOPE":
                out.append("ENVELOPE " + envelope(msg))
            elif name == "MODSEQ":
                out.append("MODSEQ %d" % msg.modseq)
            elif name == "SAVEDATE":
                out.append('SAVEDATE "%s"' % msg.savedate.strftime("%d-%b-%Y %H:%M:%S +0000"))
            elif name == "EMAILID":
                out.append('EMAILID "E%d"' % msg.uid)
            elif name == "THREADID":
                out.append('THREADID "T%d"' % msg.uid)
            elif name == "PREVIEW":
                out.append("PREVIEW " + literal(msg.text[:40]))
            elif name == "SNIPPET":
                out.append("SNIPPET " + literal(msg.text[:60]))
            elif name in ("BODYSTRUCTURE", "BODY"):
                out.append(name + " " + bodystructure(msg))
            elif name in ("RFC822", "RFC822.HEADER", "RFC822.TEXT"):
                section = {"RFC822": "", "RFC822.HEADER": "HEADER", "RFC822.TEXT": "TEXT"}[name]
                data = self.section_data(msg, section)
                out.append(f"{name} {literal(data)}")
                if not self.read_only:
                    msg.flags.add("\\Seen")
            else:
                m = re.match(r"^(BODY\.PEEK|BODY|BINARY\.PEEK|BINARY|BINARY\.SIZE)\[([^\]]*)\](?:<(\d+)\.(\d+)>)?$", name, re.S)
                if m:
                    kind, section, origin, count = m.group(1), m.group(2), m.group(3), m.group(4)
                    binary = kind.startswith("BINARY")
                    data = self.section_data(msg, section, binary)
                    if origin is not None:
                        raw_bytes = data.encode("latin-1", errors="replace")
                        start, length = int(origin), int(count)
                        data = raw_bytes[start:start + length].decode("latin-1")
                    if kind == "BINARY.SIZE":
                        out.append(f"BINARY.SIZE[{section}] {len(data.encode('latin-1', errors='replace'))}")
                    else:
                        label = ("BINARY" if binary else "BODY") + "[" + section + "]" + (f"<{origin}>" if origin is not None else "")
                        out.append(f"{label} {literal(data)}")
                        if not kind.endswith(".PEEK") and not self.read_only:
                            msg.flags.add("\\Seen")
                    continue
                raise ValueError("Unknown fetch item " + str(name))
        return "* %d FETCH (%s)" % (number, " ".join(out))

    def cmd_fetch(self, tag, args, by_uid=False):
        if not self.need_selected(tag):
            return
        items = args[1] if isinstance(args[1], list) else [args[1]]
        if len(items) == 1 and isinstance(items[0], str) and items[0].upper() in ("ALL", "FAST", "FULL"):
            items = {"ALL": ["FLAGS", "INTERNALDATE", "RFC822.SIZE", "ENVELOPE"], "FAST": ["FLAGS", "INTERNALDATE", "RFC822.SIZE"],
                     "FULL": ["FLAGS", "INTERNALDATE", "RFC822.SIZE", "ENVELOPE", "BODY"]}[items[0].upper()]
        changed_since = None
        if len(args) > 2 and isinstance(args[2], list):
            mod = args[2]
            if len(mod) >= 2 and isinstance(mod[0], str) and mod[0].upper() == "CHANGEDSINCE":
                changed_since = int(text_of(mod[1]))
                if not any(isinstance(x, str) and x.upper() == "MODSEQ" for x in items):
                    items = list(items) + ["MODSEQ"]
        for number, msg in self.messages_of(text_of(args[0]), by_uid):
            if changed_since is not None and msg.modseq <= changed_since:
                continue
            self.send(self.fetch_line(number, msg, items, by_uid))
        self.ok(tag, "FETCH")

    def cmd_uid_fetch(self, tag, args):
        self.cmd_fetch(tag, args, True)

    def cmd_store(self, tag, args, by_uid=False):
        if not self.need_selected(tag, write=True):
            return
        rest = list(args[1:])
        unchanged_since = None
        if rest and isinstance(rest[0], list) and len(rest[0]) >= 2 and text_of(rest[0][0]).upper() == "UNCHANGEDSINCE":
            unchanged_since = int(text_of(rest[0][1]))
            rest = rest[1:]
        action = text_of(rest[0]).upper()
        if action == "ANNOTATION":
            updates = self.parse_annotation_store(rest[1] if len(rest) > 1 else [])
            for _, msg in self.messages_of(text_of(args[0]), by_uid):
                if unchanged_since is not None and msg.modseq > unchanged_since:
                    continue
                for entry, attrs in updates.items():
                    current = msg.annotations.setdefault(entry, {})
                    for attr, value in attrs.items():
                        if value is None:
                            current.pop(attr, None)
                        else:
                            current[attr] = value
                msg.modseq = self.selected.highest_modseq + 1
                self.selected.highest_modseq += 1
            self.ok(tag, "STORE")
            return
        flags = set(rest[1] if isinstance(rest[1], list) else [rest[1]])
        modified = []
        for number, msg in self.messages_of(text_of(args[0]), by_uid):
            if unchanged_since is not None and msg.modseq > unchanged_since:
                modified.append(number if not by_uid else msg.uid)
                continue
            if action.startswith("+"):
                msg.flags |= flags
            elif action.startswith("-"):
                msg.flags -= flags
            else:
                msg.flags = set(flags)
            msg.modseq = self.selected.highest_modseq + 1
            self.selected.highest_modseq += 1
            if not action.endswith(".SILENT"):
                self.send("* %d FETCH (%sFLAGS (%s))" % (number, f"UID {msg.uid} " if by_uid else "", " ".join(sorted(msg.flags))))
        if modified:
            self.ok(tag, "STORE", f"[MODIFIED {self.set_text(modified)}]")
        else:
            self.ok(tag, "STORE")

    def cmd_uid_store(self, tag, args):
        self.cmd_store(tag, args, True)

    def cmd_copy(self, tag, args, by_uid=False, move=False):
        if not self.need_selected(tag, write=move):
            return
        target = self.folder(tag, args[1])
        if not target:
            return
        chosen = self.messages_of(text_of(args[0]), by_uid)
        old, new = [], []
        for _, msg in chosen:
            copy = target.add(msg.copy(0))
            copy.flags.discard("\\Deleted")
            old.append(str(msg.uid))
            new.append(str(copy.uid))
        code = f"[COPYUID {target.uid_validity} {','.join(old)} {','.join(new)}]" if chosen else ""
        if move:
            self.send(f"* OK {code + ' ' if code else ''}Moved")
            for number, msg in sorted(chosen, key=lambda item: -item[0]):
                self.selected.messages.remove(msg)
                self.send("* %d EXPUNGE" % number)
            self.ok(tag, "MOVE")
        else:
            self.ok(tag, "COPY", code)

    def cmd_uid_copy(self, tag, args):
        self.cmd_copy(tag, args, True)

    def cmd_move(self, tag, args):
        self.cmd_copy(tag, args, False, True)

    def cmd_uid_move(self, tag, args):
        self.cmd_copy(tag, args, True, True)

    def expunge(self, inside=None):
        folder = self.selected
        for number in range(len(folder.messages), 0, -1):
            msg = folder.messages[number - 1]
            if "\\Deleted" in msg.flags and (inside is None or inside(msg.uid)):
                folder.messages.pop(number - 1)
                self.send("* %d EXPUNGE" % number)

    def cmd_expunge(self, tag, args):
        if not self.need_selected(tag, write=True):
            return
        self.expunge()
        self.ok(tag, "EXPUNGE")

    def cmd_uid_expunge(self, tag, args):
        if not self.need_selected(tag, write=True):
            return
        largest = self.selected.messages[-1].uid if self.selected.messages else 0
        self.expunge(parse_set(text_of(args[0]), largest))
        self.ok(tag, "EXPUNGE")

