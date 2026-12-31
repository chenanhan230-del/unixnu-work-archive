#!/usr/bin/env python3
"""Minimal plist reader (ElementTree) - tolerant of the empty <integer></integer> the prelink blob has."""
import xml.etree.ElementTree as ET


def _value(node):
    tag = node.tag
    if tag == 'dict':
        result, key = {}, None
        for child in node:
            if child.tag == 'key':
                key = child.text or ''
            elif key is not None:
                result[key] = _value(child)
                key = None
        return result
    if tag == 'array':
        return [_value(child) for child in node]
    if tag == 'string':
        return node.text or ''
    if tag == 'integer':
        text = (node.text or '').strip()
        return int(text, 0) if text else 0
    if tag == 'real':
        text = (node.text or '').strip()
        return float(text) if text else 0.0
    if tag == 'true':
        return True
    if tag == 'false':
        return False
    if tag == 'data':
        import base64
        return base64.b64decode((node.text or '').encode())
    if tag == 'date':
        return node.text or ''
    return node.text or ''


def loads(fragment):
    """fragment is the XML body of the plist (a <dict> element, without prolog)."""
    text = fragment.decode('utf-8', 'replace').strip()
    end = text.rfind('</dict>')
    if end > 0:
        text = text[:end + len('</dict>')]
    root = ET.fromstring(text)
    if root.tag == 'plist':
        children = list(root)
        return _value(children[0]) if children else {}
    return _value(root)
