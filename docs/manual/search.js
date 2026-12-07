// The search field of the manual, at the top of the menu (added by lang.js), its results in a wide panel to the right of
// the menu (under the field on a narrow screen, where the menu is above the page): the sections whose title or text hold
// every word typed (in any order, case and accents ignored), the best first: their title first, then the most found.
// Up and Down choose, Enter opens (the page scrolled to the section, the words marked in it), Escape clears. The
// index: search-index.js (docs/make_search_index.py).
(function () {
  var lang = document.documentElement.lang === 'fr' ? 'fr' : 'en';
  var text = lang === 'fr'
    ? { placeholder: 'Rechercher', label: 'Rechercher dans la documentation', none: 'Aucun résultat' }
    : { placeholder: 'Search', label: 'Search the documentation', none: 'No result' };

  // Lower case, without accents, œ and æ as oe and ae; `at`: where each of its characters comes from in `s` (to mark
  // the words found in the text as written).
  var ligatures = { 'œ': 'oe', 'æ': 'ae', 'ß': 'ss' };
  function foldMap(s) {
    var out = '', at = [];
    for (var i = 0; i < s.length; ++i) {
      var c = s[i].toLowerCase();
      var f = ligatures[c] || c.normalize('NFD').replace(/[\u0300-\u036f]/g, '');
      for (var k = 0; k < f.length; ++k) {
        out += f[k];
        at.push(i);
      }
    }
    at.push(s.length);
    return { text: out, at: at };
  }
  function fold(s) {
    return foldMap(s).text;
  }
  function words(query) {
    return fold(query).split(/\s+/).filter(function (w) { return w.length > 0; });
  }
  function escapeHtml(s) {
    return s.replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; });
  }
  // The text with the words marked (folded the same way, so that "parametre" marks "paramètre").
  function marked(s, list) {
    var map = foldMap(s), folded = map.text, out = '', at = 0, spans = [];
    list.forEach(function (w) {
      for (var i = folded.indexOf(w); i >= 0; i = folded.indexOf(w, i + w.length))
        spans.push([map.at[i], map.at[i + w.length - 1] + 1]);
    });
    spans.sort(function (a, b) { return a[0] - b[0]; });
    spans.forEach(function (span) {
      if (span[0] < at)
        return;
      out += escapeHtml(s.slice(at, span[0])) + '<mark>' + escapeHtml(s.slice(span[0], span[1])) + '</mark>';
      at = span[1];
    });
    return out + escapeHtml(s.slice(at));
  }
  // A piece of the text around its first word found.
  function snippet(s, list) {
    var map = foldMap(s), first = -1;
    list.forEach(function (w) {
      var i = map.text.indexOf(w);
      if (i >= 0 && (first < 0 || map.at[i] < first))
        first = map.at[i];
    });
    var start = Math.max(0, first - 60), end = Math.min(s.length, start + 180);
    return (start > 0 ? '…' : '') + marked(s.slice(start, end), list) + (end < s.length ? '…' : '');
  }

  function search(query) {
    var list = words(query), found = [];
    if (!list.length || !window.ADIRC_SEARCH)
      return { list: list, found: found };
    (window.ADIRC_SEARCH[lang] || []).forEach(function (entry) {
      var heading = fold(entry[3]), body = fold(entry[4]), page = fold(entry[1]);
      var score = 0;
      for (var k = 0; k < list.length; ++k) {
        var w = list[k], inTitle = heading.indexOf(w) >= 0 || page.indexOf(w) >= 0, count = 0;
        for (var i = body.indexOf(w); i >= 0 && count < 20; i = body.indexOf(w, i + w.length))
          ++count;
        if (!inTitle && count === 0)
          return;   // every word: else not this section
        score += (inTitle ? 50 : 0) + count;
      }
      found.push({ entry: entry, score: score });
    });
    found.sort(function (a, b) { return b.score - a.score; });
    return { list: list, found: found.slice(0, 25) };
  }

  function href(entry, query) {
    return entry[0] + '?q=' + encodeURIComponent(query) + (entry[2] ? '#' + entry[2] : '');
  }

  // The field and its results, under the version in the menu.
  var nav = document.querySelector('nav');
  if (!nav)
    return;
  var box = document.createElement('div');
  box.className = 'search';
  box.innerHTML = '<input type="search" autocomplete="off" spellcheck="false">'
    + '<ol class="results" role="listbox" hidden></ol>';
  var input = box.querySelector('input'), results = box.querySelector('.results');
  input.placeholder = text.placeholder;
  input.setAttribute('aria-label', text.label);
  var anchor = nav.querySelector('.subtitle');
  nav.insertBefore(box, anchor ? anchor.nextSibling : nav.firstChild);

  // The results to the right of the menu, at the height of the field, as wide as the page leaves (at most 680 px); on a
  // narrow screen (the menu above the page), under the field.
  function place() {
    var wide = window.innerWidth > 860;
    results.classList.toggle('floating', wide);
    if (!wide) {
      results.style.left = results.style.top = results.style.width = '';
      return;
    }
    var field = input.getBoundingClientRect(), menu = nav.getBoundingClientRect();
    results.style.left = (menu.right + 8) + 'px';
    results.style.top = Math.max(8, field.top) + 'px';
    results.style.width = Math.max(320, Math.min(680, window.innerWidth - menu.right - 24)) + 'px';
  }
  window.addEventListener('resize', function () { if (!results.hidden) place(); });
  nav.addEventListener('scroll', function () { if (!results.hidden) place(); });
  // A click elsewhere closes them; the field focused again (with its words) opens them again.
  document.addEventListener('mousedown', function (event) {
    if (!box.contains(event.target))
      results.hidden = true;
  });
  input.addEventListener('focus', function () { if (input.value) show(); });

  var current = -1;
  function choose(k) {
    var items = results.querySelectorAll('li a');
    if (!items.length)
      return;
    current = (k + items.length) % items.length;
    items.forEach(function (a, i) { a.classList.toggle('chosen', i === current); });
    items[current].scrollIntoView({ block: 'nearest' });
  }
  function show() {
    var query = input.value, r = search(query);
    current = -1;
    if (!r.list.length) {
      results.hidden = true;
      results.innerHTML = '';
      return;
    }
    results.innerHTML = r.found.length
      ? r.found.map(function (f) {
          var e = f.entry, where = e[3] && e[3] !== e[1] ? e[1] + ' › ' + e[3] : e[1];
          return '<li><a href="' + escapeHtml(href(e, query)) + '"><span class="where">' + marked(where, r.list)
            + '</span><span class="snippet">' + snippet(e[4], r.list) + '</span></a></li>';
        }).join('')
      : '<li class="none">' + text.none + '</li>';
    results.hidden = false;
    place();
  }
  input.addEventListener('input', show);
  input.addEventListener('keydown', function (event) {
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      choose(current + (event.key === 'ArrowDown' ? 1 : -1));
      event.preventDefault();
    } else if (event.key === 'Enter') {
      var items = results.querySelectorAll('li a');
      if (items.length)
        location.href = items[Math.max(current, 0)].href;
      event.preventDefault();
    } else if (event.key === 'Escape') {
      input.value = '';
      show();
    }
  });

  // Opened from a result (?q=...): the words marked in the page, the field holding them.
  var query = new URLSearchParams(location.search).get('q');
  if (!query)
    return;
  input.value = query;
  var list = words(query), main = document.querySelector('main'), first = null;
  if (!main || !list.length)
    return;
  var walker = document.createTreeWalker(main, NodeFilter.SHOW_TEXT, null), nodes = [];
  for (var node = walker.nextNode(); node; node = walker.nextNode())
    if (node.parentNode && !/^(SCRIPT|STYLE|MARK)$/.test(node.parentNode.nodeName))
      nodes.push(node);
  nodes.forEach(function (n) {
    var folded = fold(n.data);
    if (!list.some(function (w) { return folded.indexOf(w) >= 0; }))
      return;
    var span = document.createElement('span');
    span.innerHTML = marked(n.data, list);
    span.querySelectorAll('mark').forEach(function (m) {
      m.className = 'hit';
      if (!first)
        first = m;
    });
    n.parentNode.replaceChild(span, n);
  });
  if (!location.hash && first)
    first.scrollIntoView({ block: 'center' });
})();
