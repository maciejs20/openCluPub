// The DOM calls openClu's page scripts use beyond the shared fake DOM of espPlatform
// (platform/test/web/support/fake_dom.js, read-only here): parentElement, nextElementSibling, before() and
// replaceWith(), added to its Element class.  Required by the page tests in test/web/*/.
'use strict';

const { Element } = require('../../../platform/test/web/support/fake_dom');

// Adds the members only once, and never over a shared one a later espPlatform version brings.
function define(name, desc) {
  if (!(name in Element.prototype)) Object.defineProperty(Element.prototype, name, desc);
}

define('parentElement', { get() { return this.parentNode; } });
define('nextElementSibling', {
  get() {
    const list = this.parentNode ? this.parentNode.children : [];
    return list[list.indexOf(this) + 1] || null;
  },
});
// Inserts `nodes` before this element in its parent.
define('before', {
  value(...nodes) {
    const parent = this.parentNode;
    for (const n of nodes) {
      if (n.parentNode) n.remove();
      n.parentNode = parent;
      parent.children.splice(parent.children.indexOf(this), 0, n);
    }
  },
});
// Puts `node` in the place of this element, which leaves its parent.
define('replaceWith', {
  value(node) {
    this.before(node);
    this.remove();
  },
});

module.exports = { Element };
