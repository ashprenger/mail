# Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>
from fake_imap_common import *


class ExtensionMixin:
    @staticmethod
    def match_annotation(pattern, name):
        regex = "".join(".*" if c == "*" else "[^/]*" if c == "%" else re.escape(c) for c in pattern)
        return re.fullmatch(regex, name) is not None

    def annotation_response(self, msg, spec):
        if not isinstance(spec, list) or len(spec) < 2:
            return "ANNOTATION ()"
        entries_token, attrs_token = spec[0], spec[1]
        entries = [text_of(x) for x in entries_token] if isinstance(entries_token, list) else [text_of(entries_token)]
        attrs = [text_of(x) for x in attrs_token] if isinstance(attrs_token, list) else [text_of(attrs_token)]
        expanded = []
        for attr in attrs:
            if attr is None:
                continue
            if attr.lower() == "value":
                expanded += ["value.priv", "value.shared"]
            else:
                expanded.append(attr.lower())
        parts = []
        for entry, values in msg.annotations.items():
            if not any(self.match_annotation(e, entry) for e in entries if e is not None):
                continue
            pairs = []
            for attr in expanded:
                if attr in values and values[attr] is not None:
                    pairs.append(f"{attr} {quote(values[attr])}")
            if pairs:
                parts.append(f"{entry} ({' '.join(pairs)})")
        return "ANNOTATION (" + " ".join(parts) + ")"

    def parse_annotation_store(self, spec):
        result = {}
        if not isinstance(spec, list):
            return result
        i = 0
        while i < len(spec):
            entry = text_of(spec[i]) if not isinstance(spec[i], list) else None
            i += 1
            if entry is None or i >= len(spec) or not isinstance(spec[i], list):
                break
            attrs = {}
            pairs = spec[i]
            i += 1
            k = 0
            while k + 1 < len(pairs):
                attr = text_of(pairs[k]); value = text_of(pairs[k + 1]); k += 2
                if attr is not None:
                    attrs[attr.lower()] = value
            result[entry] = attrs
        return result

    def cmd_conversions(self, tag, args):
        source = text_of(args[0]) if args else "*"
        target = text_of(args[1]) if len(args) > 1 else "*"
        if (source or "").upper() in ("TEXT/PLAIN", "TEXT/*", "*") and (target or "").upper() in ("TEXT/PLAIN", "TEXT/*", "*"):
            self.send('* CONVERSION "text/plain" "text/plain" ("charset" "unknown-character-replacement")')
        self.ok(tag, "CONVERSIONS")

    def converted_data(self, msg, section, binary):
        if section == "":
            return msg.raw.encode("utf-8")
        if section.upper() == "TEXT":
            return msg.text.encode("utf-8")
        if binary:
            data = self.section_data(msg, section, True)
            if not data and section.replace(".", "").isdigit():
                data = msg.text
            return data.encode("latin-1", errors="replace")
        return self.section_data(msg, section).encode("utf-8")

    def cmd_convert(self, tag, args, by_uid=False):
        if not self.need_selected(tag):
            return
        params = args[1] if len(args) > 1 else []
        items_token = args[2] if len(args) > 2 else []
        items = items_token if isinstance(items_token, list) else [items_token]
        for number, msg in self.messages_of(text_of(args[0]), by_uid):
            attrs = []
            if by_uid:
                attrs.append(f"UID {msg.uid}")
            for token in items:
                name = text_of(token) if not isinstance(token, list) else None
                if name is None:
                    continue
                name_upper = name.upper()
                m = re.match(r"^(BINARY\.SIZE|BINARY|BODYPARTSTRUCTURE|AVAILABLECONVERSIONS)\[([^\]]*)\](?:<(\d+)\.(\d+)>)?$", name_upper)
                if not m:
                    continue
                kind, section, origin, count = m.group(1), m.group(2), m.group(3), m.group(4)
                if kind == "BINARY.SIZE":
                    data = self.converted_data(msg, section, True)
                    attrs.append(f"BINARY.SIZE[{section}] {len(data)}")
                elif kind == "BINARY":
                    data = self.converted_data(msg, section, True)
                    if origin is not None:
                        start, length = int(origin), int(count)
                        data = data[start:start + length]
                    decoded = data.decode("latin-1")
                    label = f"BINARY[{section}]" + (f"<{origin}>" if origin is not None else "")
                    attrs.append(f"{label} {literal(decoded)}")
                elif kind == "AVAILABLECONVERSIONS":
                    attrs.append(f'AVAILABLECONVERSIONS[{section}] (("text/plain" "text/html"))')
                else:
                    attrs.append(f"BODYPARTSTRUCTURE[{section}] " + bodystructure(msg))
            self.send(f'* {number} CONVERTED (TAG "{tag}") ({" ".join(attrs)})')
        self.ok(tag, "UID CONVERT" if by_uid else "CONVERT")

    def cmd_uid_convert(self, tag, args):
        self.cmd_convert(tag, args, True)

