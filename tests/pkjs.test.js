const assert = require('node:assert');
const childProcess = require('node:child_process');
const os = require('node:os');
const path = require('node:path');
const fs = require('node:fs');
const test = require('node:test');
const messaging = require('../src/pkjs/messaging');
const symphony = require('../src/pkjs/symphony');
const views = require('../src/pkjs/views');
const markdown = require('../src/pkjs/markdown');

// Several chunks, with multi-byte characters that fall across chunk boundaries.
const longText = 'Ticket text with a middle dot · and an ellipsis … '.repeat(80);

const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'symphony-protocol-'));
const harness = path.join(directory, 'harness');
childProcess.execFileSync('cc', [
  '-Wall', '-I', path.join(__dirname, 'stub'), '-o', harness,
  path.join(__dirname, 'protocol_harness.c'), path.join(__dirname, '../src/c/protocol.c'),
]);
test.after(function() {
  fs.rmSync(directory, {recursive: true});
});

test('the phone reassembles long text sent by the watch', function() {
  const output = childProcess.execFileSync(harness, ['send', longText], {encoding: 'utf8'});
  const received = [];
  const receive = messaging.createReceiver(function(type, text) {
    received.push([type, text]);
  });
  const lines = output.trim().split('\n');
  assert.ok(lines.length > 1);
  lines.forEach(function(line) {
    const [type, transferId, length, offset, data] = line.split(' ');
    receive({
      Type: Number(type), TransferId: Number(transferId), Length: Number(length),
      Offset: Number(offset), Data: Array.from(Buffer.from(data, 'hex')),
    });
  });
  assert.deepStrictEqual(received, [[messaging.messageTypes.refresh, longText]]);
});

test('a later request replaces a waiting one, but never the mark that a reply was seen', function() {
  const output = childProcess.execFileSync(harness, ['queue'], {encoding: 'utf8'});
  const sent = output.trim().split('\n').map(function(line) {
    return Buffer.from(line.split(' ')[4], 'hex').toString();
  });
  assert.deepStrictEqual(sent, ['first', 'seen', 'latest']);
});

test('the watch reassembles long text sent by the phone, after an abandoned transfer', function() {
  const messages = [];
  const send = messaging.createSender(function(message, success) {
    messages.push(message);
    success();
  });
  send(messaging.messageTypes.tickets, 'abandoned'.repeat(200));
  const abandonedFirstChunk = messages[0];
  messages.length = 0;
  send(messaging.messageTypes.tickets, longText);
  assert.ok(messages.length > 1);
  const input = [abandonedFirstChunk].concat(messages).map(function(message) {
    return [message.Type, message.TransferId, message.Length, message.Offset,
      Buffer.from(message.Data).toString('hex')].join(' ');
  }).join('\n');
  const output = childProcess.execFileSync(harness, ['receive'], {input: input, encoding: 'utf8'});
  assert.strictEqual(output, messaging.messageTypes.tickets + ' ' + longText);
});

function idsOf(formatted) {
  return formatted.split('\u001e').slice(1, -1).map(function(record) {
    return record.split('\u001f')[0].replace(/\|7$/, '');
  });
}

test('tickets waiting for the user come first, newest state change first', function() {
  function ticket(id, state, changed) {
    return {id: id, title: id, state: state, state_changed_at: changed, unread: false};
  }
  const formatted = views.ticketList([
    ticket('SYM-1', 'In Progress', '2026-11-25T12:00:00+00:00'),
    ticket('SYM-2', 'Needs Input', '2026-11-25T09:00:00.000001+00:00'),
    // Later than SYM-2, although its text sorts earlier.
    ticket('SYM-3', 'QA', '2026-11-25T08:30:00.123456-01:00'),
    // The same ticket seen twice because it moved between two requests.
    ticket('SYM-4', 'In Progress', '2026-11-25T07:00:00+00:00'),
    ticket('SYM-4', 'Needs Input', '2026-11-25T11:00:00+00:00'),
    // Differ only below a millisecond.
    ticket('SYM-5', 'In Progress', '2026-11-25T06:00:00.000001+00:00'),
    ticket('SYM-6', 'In Progress', '2026-11-25T06:00:00.000002+00:00'),
  ], {page: 0, selectedId: ''}, '7');
  assert.deepStrictEqual(idsOf(formatted), ['SYM-4', 'SYM-3', 'SYM-2', 'SYM-1', 'SYM-6', 'SYM-5']);
});

test('every ticket is on a page, and the selected one decides which', function() {
  const tickets = [];
  for (let number = 0; number < 230; number++) {
    tickets.push({
      id: 'SYM-' + number, title: 'Task', state: 'QA', unread: false,
      // Newest first, so the ticket number is also its position in the list.
      state_changed_at: new Date(1e12 - number * 1000).toISOString(),
    });
  }
  const pages = [0, 1, 2].map(function(page) {
    return idsOf(views.ticketList(tickets, {page: page, selectedId: ''}, '7'));
  });
  assert.deepStrictEqual([].concat.apply([], pages), tickets.map(function(ticket) {
    return ticket.id;
  }));
  const followed = views.ticketList(tickets, {page: 0, selectedId: 'SYM-150|7'}, '7');
  assert.strictEqual(followed.split('\u001e')[0], '1\u001f3\u001f\u001f7');
  const clamped = views.ticketList(tickets, {page: 9, selectedId: ''}, '7');
  assert.strictEqual(clamped.split('\u001e')[0], '2\u001f3\u001f\u001f7');
});

test('only plain HTTPS base URLs are accepted', function() {
  assert.strictEqual(symphony.normaliseUrl(' HTTPS://Symphony.Example.com:443/ '),
    'https://symphony.example.com');
  assert.strictEqual(symphony.normaliseUrl('https://[::1]:8443/base/'), 'https://[::1]:8443/base');
  [
    'http://symphony.example.com', 'https://', 'https://user@symphony.example.com',
    'https://user:secret@symphony.example.com', 'https://symphony.example.com?a=1',
    'https://symphony.example.com/#a', 'https://symphony.example.com:0',
    'https://symphony.example.com:65536', 'https://symphony.example.com:port',
    'https://symphony.example.com\\@other.example.com',
  ].forEach(function(url) {
    assert.strictEqual(symphony.normaliseUrl(url), null, url);
  });
});

function comment(id, author, kind, body) {
  return {
    id: id, author: author, kind: kind, body: body, questions: [],
    created_at: '2026-11-25T09:00:00.000001+00:00',
  };
}

function view(comments, request) {
  const text = views.commentView(
    {id: 'SYM-1', description: 'Task', created_at: '2026-11-25T08:00:00+00:00', comments: comments,
      allowed_actions: ['reply']},
    Object.assign({wantedKey: '', section: 0, shownKey: ''}, request));
  const end = text.indexOf('\u001e');
  const header = text.slice(0, end).split('\u001f');
  return {key: header[2], section: Number(header[3]), count: Number(header[4]),
    body: text.slice(end + 1)};
}

test('a ticket opens at the latest turn-ending reply, not at a later notice', function() {
  const comments = [
    comment('c1', 'agent', 'final', 'First'),
    comment('c2', 'agent', 'context: 12k tokens', 'Second'),
    comment('c3', 'human', null, 'Thanks'),
    comment('c4', 'agent', 'ignored', 'Notice'),
    comment('c5', 'agent', 'workspace', 'Notice'),
    comment('c6', 'agent', 'restart', 'Run again, no reply needed.'),
  ];
  assert.strictEqual(view(comments).key, 'c2');
  assert.strictEqual(view(comments.slice(2)).key, '');
});

test('a long comment arrives whole, and a new reply starts at its first section', function() {
  const long = Array.from({length: 700}, function(unused, number) {
    return 'word' + number;
  }).join(' ') + ' ' + 'x'.repeat(2500);
  const comments = [comment('c1', 'agent', 'final', long)];
  const count = view(comments).count;
  assert.ok(count > 3);
  let joined = '';
  for (let section = 0; section < count; section++) {
    joined += view(comments, {section: section, shownKey: 'c1'}).body;
  }
  assert.strictEqual(joined, long);

  comments.push(comment('c2', 'agent', 'final', long));
  assert.strictEqual(view(comments, {section: 3, shownKey: 'c1'}).section, 0);
});

test('Markdown becomes text that the watch can show', function() {
  const source = [
    '## Result',
    'I added **the flag** to `run_all_the_things` \u2192 see [the notes](https://example.com).',
    '![screenshot](/files/SYM-1/3f9a-shot.png)',
    '',
    '| Name | Count |',
    '|------|------:|',
    '| a\\|b | 2 |',
    '',
    '```python',
    'value = a_b * c  # **not** emphasis',
    '```',
    '',
    '> [!QUESTION] Which storage?',
    '> - **Redis (recommended)**: survives a restart.',
    '> - [ ] In-memory',
    '',
    'Done \ud83d\ude80 \u0394',
    '',
    '*Symphony \u00b7 final \u00b7 model: strong*',
  ].join('\n');
  const files = [{name: '3f9a-shot.png', original_name: 'shot.png'}];
  assert.strictEqual(markdown.plainText(source, files), [
    'Result',
    'I added the flag to run_all_the_things -> see the notes.',
    '[shot.png]',
    '',
    'Name: a|b',
    'Count: 2',
    '',
    'value = a_b * c  # **not** emphasis',
    '',
    'Question: Which storage?',
    '\u2022 Redis (recommended): survives a restart.',
    '\u2022 In-memory',
    '',
    // Greek stays, for watches with a language pack; no font has the rocket.
    'Done ? \u0394',
  ].join('\n'));
});

const questions = [
  {kind: 'choose-one', question: 'Which *store*?', options: [{label: 'Redis'}, {label: 'Memory'}]},
  {kind: 'choose-many', question: 'Remove which?', options: [{label: 'Loop'}, {label: 'Shim*'}]},
  {kind: 'free-text', question: '\u0391 name?', options: []},
  {kind: 'choose-one', question: 'Skipped?', options: [{label: 'Yes'}]},
];

function questionTicket() {
  const reply = comment('c1', 'agent', 'final', [
    'Intro.',
    '',
    '> [!QUESTION] Which *store*?',
    '> - **Redis**: fast.',
    '',
    '> [!QUESTION] Not a card',
    '',
    '> A quote.',
  ].join('\n'));
  reply.questions = [Object.assign({}, questions[0], {question: 'Which store?'})];
  return {id: 'SYM-1', description: 'Task', created_at: '2026-11-25T08:00:00+00:00',
    comments: [reply], allowed_actions: ['reply']};
}

test('only callouts with cards are removed, and only from a reply that can be answered', function() {
  const ticket = questionTicket();
  const request = {wantedKey: '', section: 0, shownKey: ''};
  const shown = function(wanted) {
    return views.commentView(ticket, Object.assign({}, request, {wantedKey: wanted}));
  };
  assert.ok(!shown('').includes('Redis'));
  assert.ok(shown('').includes('Question: Not a card'));
  assert.ok(shown('').includes('A quote.'));
  assert.ok(shown('c1').includes('Redis'), 'history keeps the question');
  ticket.allowed_actions = [];
  assert.ok(shown('').includes('Redis'), 'without cards the question must stay readable');
});

test('answers become the comment that the API guide describes', function() {
  const ticket = questionTicket();
  ticket.comments[0].questions = questions;
  const review = views.reviewView(ticket, {
    owner: 'SYM-1|s', replyId: 'c1', note: 'Last * note.',
    answers: ['o1,', 'o0,1,', 't\u0391\u03b8\u03ae\u03bd\u03b1 \ud83d\ude80', 'o'],
  });
  assert.strictEqual(review.slice(review.indexOf('\u001e') + 1), [
    '> Which \u2217store\u2217?', '', 'Memory', '',
    '> Remove which?', '', '- Loop', '- Shim\u2217', '',
    '> \u0391 name?', '', '\u0391\u03b8\u03ae\u03bd\u03b1 \ud83d\ude80', '',
    'Last * note.',
  ].join('\n'));
});

test('sections and titles never split a character beyond U+FFFF', function() {
  // A run without spaces, so that the cuts fall by length, at an odd offset into the pairs.
  const long = 'a' + '\ud840\udc00'.repeat(1500);
  const parts = markdown.sections(long, 1000);
  assert.strictEqual(parts.join(''), long);
  parts.forEach(function(part) {
    assert.doesNotThrow(function() {
      encodeURIComponent(part);
    });
  });
  const list = views.ticketList([{
    id: 'SYM-1', title: long, state: 'QA', unread: false,
    state_changed_at: '2026-11-25T09:00:00+00:00',
  }], {page: 0, selectedId: ''}, '7');
  assert.doesNotThrow(function() {
    encodeURIComponent(list);
  });
});

test('a question with too many options for its card stays whole in the reply', function() {
  const many = function(count) {
    return {kind: 'choose-one', question: 'Pick from ' + count + '?',
      options: Array.from({length: count}, function(unused, number) {
        return {label: 'Choice ' + (number + 1), detail: ''};
      })};
  };
  const ticket = questionTicket();
  ticket.comments[0].questions = [many(29), many(30)];
  ticket.comments[0].body = ticket.comments[0].questions.map(function(card) {
    return ['> [!QUESTION] ' + card.question].concat(card.options.map(function(option) {
      return '> - ' + option.label;
    })).join('\n');
  }).join('\n\n');

  const cards = views.cardsView(ticket, 'SYM-1|s').split('\u001e').slice(1, -1).map(function(record) {
    return record.split('\u001f');
  });
  assert.strictEqual(cards[0].length, 2 + 29);
  assert.strictEqual(cards[1].length, 2, 'no partial list of options');
  assert.strictEqual(cards[1][0], 'f');

  const reply = views.commentView(ticket, {wantedKey: '', section: 0, shownKey: ''});
  assert.ok(!reply.includes('Pick from 29?'));
  for (let number = 1; number <= 30; number++) {
    assert.ok(reply.includes('\u2022 Choice ' + number + (number < 30 ? '\n' : '')), number);
  }
});
