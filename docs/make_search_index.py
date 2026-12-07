"""The search index of the manual (docs/manual/search-index.js): each page of each language cut at its titles (those
with an id), with the text under each. Read by docs/manual/search.js, the search field of the manual (no server: the
manual opens from the disk). Run after editing the pages:

    python docs/make_search_index.py
"""
import html.parser
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
MANUAL = os.path.join(HERE, 'manual')
LANGUAGES = ('fr', 'en')


class Sections(html.parser.HTMLParser):
    """The <main> of a page: its sections (a title with an id and the text up to the next one)."""

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.title = ''
        self.sections = []   # [anchor, heading, text]
        self._in_title = False
        self._main = 0
        self._heading = None   # the title being read: [anchor, text]
        self._skip = 0         # inside <script>, <style>

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == 'title':
            self._in_title = True
        elif tag == 'main':
            self._main += 1
            self.sections.append(['', '', ''])   # the text before the first title
        elif tag in ('script', 'style'):
            self._skip += 1
        elif self._main and tag in ('h1', 'h2', 'h3'):
            self._heading = [attrs.get('id', ''), '']

    def handle_endtag(self, tag):
        if tag == 'title':
            self._in_title = False
        elif tag == 'main':
            self._main -= 1
        elif tag in ('script', 'style'):
            self._skip -= 1
        elif self._heading is not None and tag in ('h1', 'h2', 'h3'):
            anchor, text = self._heading
            self._heading = None
            text = ' '.join(text.split())
            if anchor or not self.sections or self.sections[-1][1]:
                self.sections.append([anchor, text, ''])
            else:   # a title without an id: its text under the section before
                self.sections[-1][2] += ' ' + text

    def handle_data(self, data):
        if self._in_title:
            self.title += data
        elif self._skip or not self._main:
            return
        elif self._heading is not None:
            self._heading[1] += data
        elif self.sections:
            self.sections[-1][2] += data


def page_entries(path, name):
    parser = Sections()
    with open(path, encoding='utf-8') as f:
        parser.feed(f.read())
    title = re.sub(r'\s*[—-]\s*adIRC\s*$', '', ' '.join(parser.title.split()))
    entries = []
    for anchor, heading, text in parser.sections:
        text = ' '.join(text.split())
        if not heading and not text:
            continue
        entries.append([name, title, anchor, heading or title, text[:6000]])
    return entries


def build():
    index = {}
    for lang in LANGUAGES:
        folder = os.path.join(MANUAL, lang)
        entries = []
        for name in sorted(os.listdir(folder)):
            if name.endswith('.html'):
                entries += page_entries(os.path.join(folder, name), name)
        index[lang] = entries
    out = os.path.join(MANUAL, 'search-index.js')
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('// Made by docs/make_search_index.py: do not edit. [page, page title, anchor, section, text]\n')
        f.write('window.ADIRC_SEARCH = ')
        json.dump(index, f, ensure_ascii=False, separators=(',', ':'))
        f.write(';\n')
    print('written %s: %s' % (out, ', '.join('%s %d sections' % (k, len(v)) for k, v in index.items())))


if __name__ == '__main__':
    build()
