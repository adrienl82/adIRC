// The language switcher (top right): the other language, at the same place in the page; the choice is
// remembered for index.html (the page Help > Documentation opens).
document.querySelectorAll('.lang a').forEach(function (link) {
  link.addEventListener('click', function () {
    try { localStorage.setItem('adirc-doc-lang', link.getAttribute('lang')); } catch (e) {}
    if (location.hash)
      link.href = link.href.split('#')[0] + location.hash;
  });
});

// The third level of the menu: under each section of the page listed in it, its subsections (the headings of the next
// level that have an id, up to the next section), unless the menu lists them already.
(function () {
  var toc = document.querySelector('nav ol.toc');
  if (!toc)
    return;
  var listed = {};
  toc.querySelectorAll('a[href^="#"]').forEach(function (a) { listed[a.getAttribute('href')] = true; });
  toc.querySelectorAll(':scope > li > a[href^="#"]').forEach(function (a) {
    var heading = document.getElementById(a.getAttribute('href').slice(1));
    if (!heading || !/^H[1-5]$/.test(heading.tagName) || a.parentNode.querySelector('ol'))
      return;
    var level = Number(heading.tagName.charAt(1));
    var items = [];
    var all = document.querySelectorAll('main h1, main h2, main h3, main h4, main h5, main h6');
    var after = false;
    for (var i = 0; i < all.length; ++i) {
      var h = all[i];
      if (h === heading) { after = true; continue; }
      if (!after)
        continue;
      var l = Number(h.tagName.charAt(1));
      if (l <= level)
        break;
      if (l === level + 1 && h.id && !listed['#' + h.id])
        items.push(h);
    }
    if (!items.length)
      return;
    var list = document.createElement('ol');
    list.className = 'toc toc3';
    items.forEach(function (h) {
      var li = document.createElement('li');
      var link = document.createElement('a');
      link.href = '#' + h.id;
      link.textContent = h.textContent.replace(/\s+/g, ' ').trim();
      li.appendChild(link);
      list.appendChild(li);
    });
    a.parentNode.appendChild(list);
  });
})();

// Folding the menu: the page shown (its sections) and each section with subsections, by a small triangle on the right.
// The page unfolded, its sections folded but the one of the place shown (the address's anchor); a click on a section
// unfolds it. What the reader folds or unfolds is kept per page (in the browser).
(function () {
  var key = 'adirc-doc-fold:' + location.pathname.split('/').slice(-2).join('/');
  var saved = {};
  try { saved = JSON.parse(localStorage.getItem(key) || '{}'); } catch (e) {}
  var save = function () { try { localStorage.setItem(key, JSON.stringify(saved)); } catch (e) {} };
  var items = [];
  document.querySelectorAll('nav ol.pages > li').forEach(function (li) {
    if (li.querySelector(':scope > ol.toc'))
      items.push({ li: li, id: 'page', folded: false });
  });
  document.querySelectorAll('nav ol.toc > li').forEach(function (li) {
    var link = li.querySelector(':scope > a');
    if (li.querySelector(':scope > ol') && link)
      items.push({ li: li, id: link.getAttribute('href'), folded: true });
  });
  var set = function (item, folded) {
    item.li.classList.toggle('folded', folded);
    item.button.setAttribute('aria-expanded', String(!folded));
  };
  // The section of the place shown: unfolded (and its page).
  var reveal = function (hash) {
    if (!hash)
      return;
    items.forEach(function (item) {
      var match = Array.prototype.some.call(item.li.querySelectorAll('a[href]'), function (a) {
        return a.getAttribute('href') === hash;
      });
      if (match)
        set(item, false);
    });
  };
  items.forEach(function (item) {
    var button = document.createElement('button');
    button.type = 'button';
    button.className = 'fold';
    button.setAttribute('aria-label', document.documentElement.lang === 'fr' ? 'Replier ou déplier' : 'Fold or unfold');
    item.button = button;
    item.li.classList.add('foldable');
    item.li.insertBefore(button, item.li.firstChild);
    set(item, item.id in saved ? saved[item.id] : item.folded);
    button.addEventListener('click', function () {
      var folded = !item.li.classList.contains('folded');
      set(item, folded);
      saved[item.id] = folded;
      save();
    });
    var link = item.li.querySelector(':scope > a');
    if (link && item.id !== 'page')
      link.addEventListener('click', function () { set(item, false); });
  });
  reveal(location.hash);
  window.addEventListener('hashchange', function () { reveal(location.hash); });
})();

// The search field of the menu (search.js), after its index (search-index.js): both next to this file.
(function () {
  var self = document.currentScript || document.querySelector('script[src$="lang.js"]');
  var base = self ? self.src.replace(/lang\.js(\?.*)?$/, '') : '../';
  var index = document.createElement('script');
  index.src = base + 'search-index.js';
  index.onload = function () {
    var search = document.createElement('script');
    search.src = base + 'search.js';
    document.head.appendChild(search);
  };
  document.head.appendChild(index);
})();
