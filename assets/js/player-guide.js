(() => {
  const root = document.querySelector('.pg-layout');
  const nav = root.querySelector('#pg-nav');
  const button = root.querySelector('button');
  const input = root.querySelector('#pg-q');
  const results = root.querySelector('#pg-results');
  const status = root.querySelector('[role=status]');
  const links = [...nav.querySelectorAll('a')];
  const articles = links.map(link => document.getElementById(link.hash.slice(1)));
  const mobile = matchMedia('(max-width: 820px)');
  const bar = document.querySelector('.topbar');
  const normalize = text => text.toLowerCase().replace(/[’']/g, '').replace(/[^a-z0-9]+/g, ' ').trim();
  // Build the search index from the same headings and text readers see.
  const index = [];
  for (const article of articles) {
    const topic = article.querySelector('h2').lastChild.textContent;
    let entry = {id: article.id, topic, title: topic, body: ''};
    index.push(entry);
    for (const node of article.children) {
      if (node.matches('h3')) {
        entry = {id: node.id, topic, title: node.textContent, body: ''};
        index.push(entry);
      } else if (!node.matches('h2')) entry.body += ' ' + node.textContent;
    }
  }
  function toggle(open) {
    nav.classList.toggle('open', open);
    button.setAttribute('aria-expanded', String(open));
    results.hidden = true;
  }
  function search() {
    toggle(false);
    const query = normalize(input.value);
    results.replaceChildren();
    status.textContent = '';
    if (!query) return;
    const matches = index.filter(item => {
      const text = normalize(item.title + ' ' + item.body);
      return query.split(' ').every(word => text.includes(word));
    });
    matches.sort((a,b) => Number(normalize(b.title).includes(query)) - Number(normalize(a.title).includes(query)));
    status.textContent = matches.length + ' results';
    for (const item of matches) {
      const link = document.createElement('a');
      link.href = '#' + item.id;
      if (item.topic !== item.title) {
        const label = document.createElement('small');
        label.textContent = item.topic;
        link.append(label);
      }
      link.append(item.title);
      results.append(link);
    }
    if (!matches.length) {
      const message = document.createElement('p');
      message.textContent = 'No matches. Try “rings”, “boost” or “music”.';
      results.append(message);
    }
    results.hidden = false;
  }
  input.addEventListener('input', search);
  input.addEventListener('focus', search);
  input.addEventListener('click', search);
  button.addEventListener('click', () => toggle(!nav.classList.contains('open')));
  input.addEventListener('keydown', e => {
    const first = results.querySelector('a');
    if (!first || results.hidden) return;
    if (e.key === 'Enter') first.click();
    if (e.key === 'ArrowDown') { e.preventDefault(); first.focus(); }
  });
  document.addEventListener('keydown', e => {
    if (e.key !== 'Escape') return;
    if (!results.hidden) input.focus();
    if (nav.classList.contains('open')) button.focus();
    toggle(false);
  });
  document.addEventListener('click', e => {
    if (!e.target.closest('.pg-aside') || e.target.closest('.pg-aside a')) toggle(false);
  });
  document.addEventListener('focusin', e => {
    if (!e.target.closest('.pg-aside')) toggle(false);
  });
  function layout() {
    root.style.setProperty('--pg-top', bar.offsetHeight + 'px');
    button.hidden = !mobile.matches;
    toggle(false);
  }
  let current;
  function track() {
    const line = parseFloat(getComputedStyle(document.documentElement).scrollPaddingTop)
      + parseFloat(getComputedStyle(articles[0]).scrollMarginTop) + 18;
    let next = 0;
    articles.forEach((article,i) => { if (article.getBoundingClientRect().top <= line) next = i; });
    if (next === current) return;
    current = next;
    links.forEach((link,i) => {
      if (i === current) link.setAttribute('aria-current','location');
      else link.removeAttribute('aria-current');
    });
  }
  input.closest('.pg-search').hidden = false;
  root.classList.add('pg-ready');
  layout();
  track();
  new ResizeObserver(layout).observe(bar);
  mobile.addEventListener('change', layout);
  window.addEventListener('scroll', track, {passive:true});
})();
