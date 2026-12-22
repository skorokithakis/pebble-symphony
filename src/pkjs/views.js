// Builds the text of each watch screen from what the API returned.
const markdown = require('./markdown');

const fieldSeparator = '\u001f';
const recordSeparator = '\u001e';
const ticketsPerPage = 100;
const commentsPerPage = 40;
const sectionLength = 1000;
const maximumTitleLength = 80;
// The watch's screen holds these, and the three rows that follow them. A question with more
// stays in the reply, where all its options can be read, and is answered by voice.
const maximumOptions = 29;
const descriptionKey = 'description';
const months = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];

const listedStates = [
  {name: 'Needs Input', group: 0},
  {name: 'QA', group: 0},
  {name: 'In Progress', group: 1},
];

// Control characters would break the list format, and the watch fonts have no emoji.
function cleanText(text) {
  return String(text)
    .replace(/[\ud83c-\ud83e][\udc00-\udfff]|[\u200d\ufe0f]/g, '')
    .replace(/[\u0000-\u0020\u007f-\u009f]+/g, ' ')
    .trim();
}

function truncate(text, length) {
  // The cut must not leave half of a character beyond U+FFFF.
  return text.length > length ?
    text.slice(0, length - 1).replace(/[\ud800-\udbff]$/, '') + '\u2026' :
    text;
}

// In microseconds, which not every phone's JavaScript engine can parse by itself.
function parseTime(timestamp) {
  const fraction = /\.(\d+)/.exec(timestamp);
  return Date.parse(timestamp.replace(/\.\d+/, '')) * 1000 +
    Number(((fraction ? fraction[1] : '') + '000000').slice(0, 6));
}

function formatTime(timestamp) {
  const time = new Date(parseTime(timestamp) / 1000);
  const twoDigits = function(number) {
    return (number < 10 ? '0' : '') + number;
  };
  return time.getDate() + ' ' + months[time.getMonth()] + ' ' +
    twoDigits(time.getHours()) + ':' + twoDigits(time.getMinutes());
}

// Returns the page that holds the selected item, or else the requested page.
function listPage(items, pageSize, request, owner, stamp) {
  const pageCount = Math.max(1, Math.ceil(items.length / pageSize));
  const selected = items.map(function(item) {
    return item.id;
  }).indexOf(request.selectedId);
  const page = selected >= 0 ?
    Math.floor(selected / pageSize) :
    Math.min(request.page, pageCount - 1);
  const records = items.slice(page * pageSize, (page + 1) * pageSize).map(function(item) {
    return [item.id, item.unread ? '1' : '0', item.title, item.meta].join(fieldSeparator);
  });
  records.unshift([page, pageCount, owner, stamp].join(fieldSeparator));
  return records.join(recordSeparator) + recordSeparator;
}

function ticketList(tickets, request, stamp) {
  const byId = {};
  // The states are fetched separately, so a ticket that moves in between can appear twice.
  tickets.forEach(function(ticket) {
    const known = byId[ticket.id];
    if (!known || parseTime(ticket.state_changed_at) > parseTime(known.state_changed_at)) {
      byId[ticket.id] = ticket;
    }
  });

  function stateOf(ticket) {
    return listedStates.filter(function(state) {
      return state.name === ticket.state;
    })[0];
  }

  const items = Object.keys(byId)
    .map(function(id) {
      return byId[id];
    })
    .filter(stateOf)
    .sort(function(first, second) {
      return stateOf(first).group - stateOf(second).group ||
        parseTime(second.state_changed_at) - parseTime(first.state_changed_at);
    })
    .map(function(ticket) {
      return {
        // The owner of everything opened from this row.
        id: ticket.id + '|' + stamp,
        unread: ticket.unread,
        title: truncate(cleanText(ticket.title), maximumTitleLength),
        meta: ticket.id + ' \u00b7 ' + ticket.state,
      };
    });
  return listPage(items, ticketsPerPage, request, '', stamp);
}

// Every comment, newest first, and then the description.
function entries(ticket) {
  const comments = ticket.comments.map(function(comment) {
    return {
      key: comment.id,
      author: comment.author === 'agent' ? 'Agent' : 'You',
      comment: comment,
    };
  }).reverse();
  comments.push({
    key: descriptionKey,
    author: 'Description',
    comment: {
      body: ticket.description,
      files: ticket.files,
      created_at: ticket.created_at,
      questions: [],
    },
  });
  return comments;
}

function heading(entry) {
  return entry.author + ' \u00b7 ' + formatTime(entry.comment.created_at);
}

function historyList(ticket, request) {
  const items = entries(ticket).map(function(entry) {
    const text = markdown.plainText(entry.comment.body, entry.comment.files);
    return {
      id: entry.key,
      unread: false,
      title: truncate(cleanText(text), maximumTitleLength),
      meta: heading(entry),
    };
  });
  return listPage(items, commentsPerPage, request, request.owner);
}

// The rules are the API guide's: notices do not end a turn.
function endsTurn(comment) {
  const kind = String(comment.kind);
  if (comment.author !== 'agent') {
    return false;
  }
  if (kind === 'restart') {
    return comment.body.indexOf('no reply needed') < 0;
  }
  return /^(final( \u00b7 .*)?|context: .*|error|cleanup|qa)$/.test(kind);
}

function fitsOnCard(card) {
  return card.options.length <= maximumOptions;
}

// The reply that the ticket opens at, whose questions can be answered.
function latestReply(ticket) {
  return entries(ticket).filter(function(entry) {
    return endsTurn(entry.comment);
  })[0];
}

function answerableQuestions(ticket) {
  const reply = latestReply(ticket);
  return reply && ticket.allowed_actions.indexOf('reply') >= 0 ? reply.comment.questions : [];
}

// The watch names either a comment, or none to follow the latest reply. Returns the text of
// one section of it.
function commentView(ticket, request) {
  const entry = request.wantedKey ?
    entries(ticket).filter(function(candidate) {
      return candidate.key === request.wantedKey;
    })[0] :
    latestReply(ticket);

  let key = '';
  let title = '';
  let parts = ['No reply from the agent yet.'];
  if (entry) {
    key = entry.key;
    title = heading(entry);
    const count = entry.comment.questions.length;
    if (count) {
      title += '\n' + count + (count === 1 ? ' question' : ' questions');
    }
    // Questions that have cards are answered there. History keeps the whole reply.
    const body = !request.wantedKey && answerableQuestions(ticket).length ?
      markdown.withoutQuestions(entry.comment.body, entry.comment.questions.filter(fitsOnCard)) :
      entry.comment.body;
    parts = markdown.sections(markdown.plainText(body, entry.comment.files), sectionLength);
  }
  // A reply that has just arrived is read from its start.
  const section = key === request.shownKey ? Math.min(request.section, parts.length - 1) : 0;
  return [request.owner, request.wantedKey, key, section, parts.length, title]
    .join(fieldSeparator) + recordSeparator + parts[section];
}

// The menu has an entry for each action the server allows, and always the history.
function menuList(ticket, request, owner, hasCannedReplies) {
  const allowed = function(action) {
    return ticket.allowed_actions.indexOf(action) >= 0;
  };
  const items = [
    ['answer', 'Answer questions', answerableQuestions(ticket).length > 0],
    ['voice', 'Reply by voice', allowed('reply')],
    ['canned', 'Canned reply', allowed('reply') && hasCannedReplies],
    ['history', 'Older comments', true],
    ['done', 'Done', allowed('done')],
    ['park', 'Park', allowed('park')],
    ['qa', 'Start QA', allowed('qa')],
    ['stop', 'Stop', allowed('stop')],
  ].filter(function(entry) {
    return entry[2];
  }).map(function(entry) {
    return {id: entry[0], unread: false, title: entry[1], meta: ''};
  });
  return listPage(items, items.length, request, owner);
}

// The watch sends a reply's title back, so it must be the whole reply.
function cannedList(replies, request, owner) {
  const items = replies.map(function(reply, index) {
    return {id: String(index), unread: false, title: reply, meta: ''};
  });
  return listPage(items, commentsPerPage, request, owner);
}

// Text for one field of a card.
function cardText(text) {
  return cleanText(markdown.fontSafe(String(text || '')));
}

// Returns null when there is nothing to answer.
function cardsView(ticket, owner) {
  const questions = answerableQuestions(ticket);
  if (!questions.length) {
    return null;
  }
  const records = questions.map(function(card) {
    const kind = {'choose-many': 'm', 'free-text': 'f'}[card.kind] || 'o';
    if (!fitsOnCard(card)) {
      // Shown like a free-text question, which the watch offers only voice and Skip for.
      return ['f', cardText(card.question) + '\n\nToo many options to pick from here (' +
        card.options.length + '). They are all in the reply. Answer by voice.']
        .join(fieldSeparator);
    }
    const options = card.options.map(function(option) {
      return cardText(option.label) + (option.recommended ? ' (recommended)' : '') +
        (option.detail ? '\n' + cardText(option.detail) : '');
    });
    return [kind, cardText(card.question)].concat(options).join(fieldSeparator);
  });
  records.unshift([owner, latestReply(ticket).key].join(fieldSeparator));
  return records.join(recordSeparator) + recordSeparator;
}

// Symphony takes a comment that contains "*Symphony \u00b7 " for one of its own.
function copied(text) {
  return text.replace(/\*/g, '\u2217');
}

// The comment to post, laid out as the API guide says. It uses the server's own text for
// questions and options, not the text that was made fit for the watch.
function answerBody(questions, answers, note) {
  const blocks = [];
  questions.forEach(function(card, index) {
    const answer = answers[index] || 'o';
    let value = '';
    if (answer.charAt(0) === 't') {
      value = answer.slice(1);
    } else {
      const labels = answer.slice(1).split(',').filter(Boolean).map(function(number) {
        return copied(card.options[Number(number)].label);
      });
      if (card.kind === 'choose-many') {
        value = labels.map(function(label) {
          return '- ' + label;
        }).join('\n');
      } else {
        value = labels.join('');
      }
    }
    if (value) {
      blocks.push('> ' + copied(card.question) + '\n\n' + value);
    }
  });
  if (note) {
    blocks.push(note);
  }
  return blocks.join('\n\n');
}

function isLatestReply(ticket, replyId) {
  const reply = latestReply(ticket);
  return Boolean(reply) && reply.key === replyId;
}

// Returns null when the reply the answers are for is no longer the latest.
function reviewView(ticket, request) {
  if (!isLatestReply(ticket, request.replyId)) {
    return null;
  }
  return [request.owner, request.replyId, request.draft].join(fieldSeparator) + recordSeparator +
    answerBody(latestReply(ticket).comment.questions, request.answers, request.note);
}

function parseComposeRequest(text) {
  const fields = text.split(fieldSeparator);
  const owner = parseOwner(fields[0]);
  return {
    owner: fields[0],
    ticketId: owner.ticketId,
    stamp: owner.stamp,
    draft: fields[1],
    replyId: fields[2],
    note: fields[3],
    answers: fields.slice(4),
  };
}

// An owner is "ticket id|server stamp", as the ticket list named it.
function parseOwner(owner) {
  const fields = owner.split('|');
  return {ticketId: fields[0], stamp: fields[1]};
}

function parseOwnedListRequest(text) {
  const fields = text.split(fieldSeparator);
  const owner = parseOwner(fields[0]);
  return {
    owner: fields[0],
    ticketId: owner.ticketId,
    stamp: owner.stamp,
    page: Number(fields[1]) || 0,
    selectedId: fields[2] || '',
  };
}

function parsePerformRequest(text) {
  const fields = text.split(fieldSeparator);
  const owner = parseOwner(fields[0]);
  return {
    ticketId: owner.ticketId,
    stamp: owner.stamp,
    key: fields[1],
    action: fields[2],
    replyId: fields[3],
    text: fields[4],
  };
}

function performResult(key, error) {
  return key + fieldSeparator + (error || '');
}

// The requests are the watch's fields, joined with the field separator.
function parseListRequest(text) {
  const fields = text.split(fieldSeparator);
  return {page: Number(fields[0]) || 0, selectedId: fields[1] || ''};
}

function parseCommentRequest(text) {
  const fields = text.split(fieldSeparator);
  const owner = parseOwner(fields[0]);
  return {
    owner: fields[0],
    ticketId: owner.ticketId,
    stamp: owner.stamp,
    wantedKey: fields[1],
    section: Number(fields[2]) || 0,
    shownKey: fields[3],
  };
}

function parseSeen(text) {
  const fields = text.split(fieldSeparator);
  const owner = parseOwner(fields[0]);
  return {ticketId: owner.ticketId, stamp: owner.stamp, commentId: fields[1]};
}

module.exports = {
  ticketList: ticketList,
  historyList: historyList,
  commentView: commentView,
  menuList: menuList,
  cardsView: cardsView,
  reviewView: reviewView,
  isLatestReply: isLatestReply,
  parseOwner: parseOwner,
  parseComposeRequest: parseComposeRequest,
  cannedList: cannedList,
  parseOwnedListRequest: parseOwnedListRequest,
  parsePerformRequest: parsePerformRequest,
  performResult: performResult,
  parseListRequest: parseListRequest,
  parseSeen: parseSeen,
  parseCommentRequest: parseCommentRequest,
};
