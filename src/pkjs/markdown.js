// Turns a comment's Markdown into the plain text that the watch can show.

const replacements = {
  '\u2192': '->', '\u2190': '<-', '\u21d2': '=>', '\u2264': '<=', '\u2265': '>=', '\u2260': '!=',
  '\u2212': '-', '\u2010': '-', '\u2011': '-', '\u2217': '*', '\u00a0': ' ', '\u2009': ' ',
  '\u2713': '[x]', '\u2714': '[x]', '\u2705': '[x]', '\u2500': '-', '\u2502': '|',
  '\u251c': '|', '\u2514': '`', '\u00d7': 'x',
};

// Letters of every script are kept, for watches with a language pack. Emoji and symbols that
// no font has are replaced: the blocks from U+2000 to U+2BFF, private use and U+1F000 up.
function fontSafe(text) {
  return text
    .replace(/\t/g, '  ')
    .replace(/[\u0000-\u0009\u000b-\u001f\u007f-\u009f\u00ad\u200b\ufe0f]/g, '')
    .replace(/[\ud83c-\ud83e][\udc00-\udfff]|[\u00a0\u00d7\u2000-\u200a\u2010-\u2bff\ue000-\uf8ff]/g,
      function(character) {
        if (/[\u2013\u2014\u2018\u2019\u201c\u201d\u2022\u2026\u20ac]/.test(character)) {
          return character;
        }
        return Object.prototype.hasOwnProperty.call(replacements, character) ?
          replacements[character] : '?';
      });
}

function fileName(target, files) {
  const last = target.split(/[?#]/)[0].split('/').pop();
  const known = (files || []).filter(function(file) {
    return encodeURIComponent(file.name) === last || file.name === last;
  })[0];
  return known ? known.original_name : last;
}

// Code spans are kept as they are: odd parts of the split are inside backticks.
function inline(line, files) {
  return line.split(/(`+[^`]*`+)/).map(function(part, index) {
    if (index % 2) {
      return part.replace(/^`+|`+$/g, '');
    }
    return part
      .replace(/!\[[^\]]*\]\(<?([^)>\s]+)>?[^)]*\)/g, function(match, target) {
        return '[' + fileName(target, files) + ']';
      })
      .replace(/\[([^\]]*)\]\([^)]*\)/g, '$1')
      .replace(/<(https?:\/\/[^>\s]+)>/g, '$1')
      .replace(/\*\*([^*]+)\*\*|__([^_]+)__|~~([^~]+)~~/g, '$1$2$3')
      .replace(/(^|[^\w*])\*([^\s*](?:[^*]*[^\s*])?)\*(?![\w*])/g, '$1$2')
      .replace(/(^|[^\w])_([^\s_](?:[^_]*[^\s_])?)_(?!\w)/g, '$1$2')
      .replace(/\\([\\`*_{}\[\]()#+.!|>-])/g, '$1');
  }).join('');
}

function cells(line, files) {
  return line
    .trim()
    .replace(/\\\|/g, '\u0000')
    .replace(/^\||\|$/g, '')
    .split('|')
    .map(function(cell) {
      return inline(cell.replace(/\u0000/g, '|').trim(), files);
    });
}

function isTableRule(line) {
  return line !== undefined && line.indexOf('|') >= 0 && /^[\s|:-]*-[\s|:-]*$/.test(line);
}

// Takes out the question callouts that the watch shows as cards instead. Other quotes, and
// callouts that do not match a card, are ordinary text.
function withoutQuestions(markdown, questions) {
  const asked = questions.map(function(card) {
    return card.question.trim();
  });
  const kept = [];
  let inCallout = false;
  let fenced = false;
  String(markdown).replace(/\r\n?/g, '\n').split('\n').forEach(function(line) {
    if (/^\s*(`{3,}|~{3,})/.test(line)) {
      fenced = !fenced;
    }
    const callout = !fenced && /^\s{0,3}>\s?\[!QUESTION\](.*)$/i.exec(line);
    if (callout) {
      inCallout = asked.indexOf(inline(callout[1].trim()).trim()) >= 0;
    } else if (inCallout && !/^\s{0,3}>/.test(line)) {
      inCallout = false;
    }
    if (!inCallout) {
      kept.push(line);
    }
  });
  return kept.join('\n');
}

function plainText(markdown, files) {
  const lines = String(markdown)
    .replace(/\r\n?/g, '\n')
    .replace(/\n*\*Symphony \u00b7 [^\n]*\*\s*$/, '')
    .split('\n');
  const output = [];
  let fence = null;
  for (let index = 0; index < lines.length; index++) {
    // Quotes, question callouts among them, read as ordinary text.
    let line = lines[index].replace(/^(\s{0,3}>\s?)+/, '');
    const marker = /^\s*(`{3,}|~{3,})/.exec(line);
    if (fence) {
      if (marker && marker[1].indexOf(fence) === 0) {
        fence = null;
      } else {
        output.push(line);
      }
      continue;
    }
    if (marker) {
      fence = marker[1];
      continue;
    }
    if (line.indexOf('|') >= 0 && isTableRule(lines[index + 1])) {
      // A narrow screen has no room for columns, so each row becomes "heading: value" lines.
      const headings = cells(line, files);
      index += 2;
      while (index < lines.length && lines[index].indexOf('|') >= 0) {
        cells(lines[index], files).forEach(function(value, column) {
          output.push((headings[column] ? headings[column] + ': ' : '') + value);
        });
        output.push('');
        index++;
      }
      index--;
      continue;
    }
    if (/^\s*([-*_])(\s*\1){2,}\s*$/.test(line)) {
      output.push('');
      continue;
    }
    line = line
      .replace(/^\[!QUESTION\]\s*/i, 'Question: ')
      .replace(/^\s{0,3}#{1,6}\s+/, '')
      .replace(/^(\s*)[-*+]\s+(\[ \]\s+)?/, '$1\u2022 ');
    output.push(inline(line, files));
  }
  return fontSafe(output.join('\n').replace(/<!--[\s\S]*?-->/g, ''))
    .replace(/\n{3,}/g, '\n\n')
    .trim();
}

// Cuts long text after a line or word where it can. The sections join back to the whole text.
function sections(text, length) {
  const result = [];
  let start = 0;
  while (text.length - start > length) {
    const window = text.slice(start, start + length);
    let end = window.lastIndexOf('\n') + 1;
    if (end < length / 2) {
      end = window.lastIndexOf(' ') + 1;
    }
    end = end || length;
    // Never between the two halves of a character beyond U+FFFF.
    if (/[\ud800-\udbff]/.test(text.charAt(start + end - 1))) {
      end--;
    }
    result.push(text.slice(start, start + end));
    start += end;
  }
  result.push(text.slice(start));
  return result;
}

module.exports = {
  fontSafe: fontSafe,
  plainText: plainText,
  withoutQuestions: withoutQuestions,
  sections: sections,
};
