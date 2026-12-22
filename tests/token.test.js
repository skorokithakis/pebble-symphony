// Runs the whole phone script, with the real Clay, to check where the API token can end up.
const assert = require('node:assert');
const Module = require('node:module');
const path = require('node:path');
const test = require('node:test');

const token = 'dummy-token-for-isolation';
const listeners = {};
const storage = {};
const requests = [];
const openedUrls = [];
const watchMessages = [];
const logs = [];
let response;

global.Pebble = {
  platform: 'pypkjs',
  addEventListener(name, listener) {
    (listeners[name] = listeners[name] || []).push(listener);
  },
  openURL(url) {
    openedUrls.push(url);
  },
  sendAppMessage(message, success) {
    watchMessages.push(message);
    success();
  },
  getAccountToken() {
    return '';
  },
  getWatchToken() {
    return '';
  },
};
global.localStorage = {
  getItem(key) {
    return key in storage ? storage[key] : null;
  },
  setItem(key, value) {
    storage[key] = String(value);
  },
  removeItem(key) {
    delete storage[key];
  },
};
global.XMLHttpRequest = function() {
  const headers = {};
  this.open = function(method, url) {
    this.url = url;
  };
  this.setRequestHeader = function(name, value) {
    headers[name] = value;
  };
  this.send = function(body) {
    requests.push({url: this.url, authorization: headers.Authorization, body: body});
    this.status = response.status;
    this.responseText = response.body;
    this.onload();
  };
};
console.log = console.error = function(...values) {
  logs.push(values.join(' '));
};

// The Pebble build provides these two modules; Clay's package entry only works inside it.
const resolve = Module._resolveFilename;
Module._resolveFilename = function(name, ...rest) {
  if (name === '@rebble/clay') {
    return path.join(__dirname, '../node_modules/@rebble/clay/dist/js/index.js');
  }
  return name === 'message_keys' ? name : resolve.call(this, name, ...rest);
};
require.cache.message_keys = {id: 'message_keys', filename: 'message_keys', loaded: true, exports: {}};
require('../src/pkjs/index');

function emit(name, event) {
  listeners[name].forEach(function(listener) {
    listener(event);
  });
}

function save(url, apiToken) {
  emit('webviewclosed', {response: encodeURIComponent(JSON.stringify({
    SymphonyUrl: {value: url},
    ApiToken: {value: apiToken},
    CannedReplies: {value: 'approved'},
  }))});
}

function watchText() {
  return watchMessages.map(function(message) {
    return Buffer.from(message.Data).toString();
  }).join('\n');
}

test('the token only goes to the server it was entered for', function() {
  // A server that repeats the token back must not get it onto the watch.
  response = {status: 500, body: JSON.stringify({error: token})};
  emit('ready');
  save('https://symphony.example.com', token);
  // A new server makes the watch ask for its list again.
  ask(1, ['0', '']);
  save('https://symphony.example.com/', '');
  assert.strictEqual(requests.length, 6);
  requests.forEach(function(request) {
    assert.ok(request.url.startsWith('https://symphony.example.com/api/v1/'));
    assert.strictEqual(request.authorization, 'Bearer ' + token);
  });

  emit('showConfiguration');
  const emulatorPage = decodeURIComponent(openedUrls.pop());
  assert.ok(emulatorPage.startsWith('data:'), 'the emulator must not use a remote page');
  assert.ok(!/<(input|textarea|form)/i.test(emulatorPage), 'nothing to type a credential into');
  Pebble.platform = 'ios';
  emit('showConfiguration');
  Pebble.platform = 'pypkjs';
  const page = decodeURIComponent(openedUrls.pop());
  assert.ok(page.includes('https://symphony.example.com'));
  assert.ok(!page.includes(token));

  requests.length = 0;
  save('https://other.example.com', '');
  save('https://symphony.example.com', '');
  assert.strictEqual(requests.length, 0);

  assert.ok(watchText().includes('The server reported an error.'));
  assert.ok(!watchText().includes(token));
  assert.ok(!logs.join('\n').includes(token));
});

// Sends a request the way the watch does.
function ask(type, fields) {
  const data = Array.from(Buffer.from(fields.join('\u001f')));
  emit('appmessage', {payload: {
    Type: type, TransferId: 1, Length: data.length, Offset: 0, Data: data,
  }});
}

// The owner that the ticket list gives a ticket on the current server.
function ownerOf(ticketId) {
  return ticketId + '|' + storage['server-generation'];
}

function ticketWith(comments) {
  return {status: 200, body: JSON.stringify({
    id: 'SYM-1', description: 'Task', created_at: '2026-11-25T08:00:00+00:00', comments: comments,
    allowed_actions: ['reply'],
  })};
}

function agentReply(id, questions) {
  return {
    id: id, author: 'agent', kind: 'final', body: 'Done.', questions: questions || [],
    created_at: '2026-11-25T09:00:00+00:00',
  };
}

function requestsTo(suffix) {
  return requests.filter(function(request) {
    return request.url.endsWith(suffix);
  });
}

test('a reply is marked as seen only when the watch says it showed it', function() {
  save('https://symphony.example.com', token);
  response = ticketWith([agentReply('c1')]);
  requests.length = 0;
  ask(5, [ownerOf('SYM-1'), '', '0', '']);
  emit('ready');
  assert.strictEqual(requestsTo('/seen').length, 0, 'delivery is not reading');
  ask(19, [ownerOf('SYM-1'), 'c1']);
  assert.deepStrictEqual(requestsTo('/seen').map(function(post) {
    return post.body;
  }), ['{"comment_id":"c1"}']);
});

test('a reply goes once to the server it was written for, and keeps its key', function() {
  save('https://symphony.example.com', token);
  const owner = ownerOf('SYM-1');
  requests.length = 0;
  watchMessages.length = 0;

  response = {status: 409, body: JSON.stringify({error: token})};
  ask(13, [owner, 'key-1', 'reply', '', 'approved']);
  response = {status: 201, body: '{}'};
  ask(13, [owner, 'key-1', 'reply', '', 'approved']);
  // A refresh of the phone's own must not send it again.
  emit('ready');
  assert.deepStrictEqual(requestsTo('/comments').map(function(post) {
    return JSON.parse(post.body);
  }), [
    {body: 'approved', idempotency_key: 'key-1'},
    {body: 'approved', idempotency_key: 'key-1'},
  ]);
  assert.ok(watchText().includes('key-1\u001fThe ticket does not take replies now.'));
  // Then success: the key with no error.
  assert.ok(watchMessages.some(function(message) {
    return Buffer.from(message.Data).toString() === 'key-1\u001f';
  }));
  assert.ok(!watchText().includes(token));
});

test('old answers are not posted, even when the same text is already on the ticket', function() {
  save('https://symphony.example.com', token);
  const human = Object.assign(agentReply('c2'), {author: 'human', kind: null, body: 'answer'});
  response = ticketWith([agentReply('c1'), human, agentReply('c3')]);
  requests.length = 0;
  watchMessages.length = 0;
  ask(13, [ownerOf('SYM-1'), 'key-old', 'reply', 'c1', 'answer']);
  assert.strictEqual(requestsTo('/comments').length, 0);
  assert.ok(watchText().includes('key-old\u001fA newer reply has arrived'));
});

test('a review names the draft it was written from', function() {
  save('https://symphony.example.com', token);
  const card = {kind: 'free-text', question: 'Name?', options: []};
  response = ticketWith([agentReply('c1', [card])]);
  watchMessages.length = 0;
  ask(17, [ownerOf('SYM-1'), '41', 'c1', '', 'tfirst']);
  assert.strictEqual(watchText().split('\u001e')[0], [ownerOf('SYM-1'), 'c1', '41'].join('\u001f'));
});

test('changing the server leaves behind everything opened before, even on the way back', function() {
  save('https://symphony.example.com', token);
  const owner = ownerOf('SYM-1');
  const card = {kind: 'free-text', question: 'Name?', options: []};
  response = ticketWith([agentReply('c1', [card])]);
  watchMessages.length = 0;
  save('https://other.example.com', token);
  assert.deepStrictEqual(watchMessages.map(function(message) {
    return message.Type;
  }), [20]);
  save('https://symphony.example.com', token);

  requests.length = 0;
  watchMessages.length = 0;
  // Read, history, menu, canned replies, cards, review, send, seen and check, all from a
  // watch that missed the change. Each is answered by telling it again.
  ask(5, [owner, '', '0', '']);
  ask(7, [owner, '0', '']);
  ask(9, [owner, '0', '']);
  ask(11, [owner, '0', '']);
  ask(15, [owner]);
  ask(17, [owner, '1', 'c1', '', 'tx']);
  ask(13, [owner, 'key-stale', 'reply', '', 'approved']);
  ask(19, [owner, 'c1']);
  ask(21, [owner]);
  // The phone's own repeat of the last of these must not act on it either.
  emit('ready');
  assert.strictEqual(requests.length, 0);
  assert.ok(watchMessages.length >= 9);
  assert.ok(watchMessages.every(function(message) {
    return message.Type === 20;
  }));

  watchMessages.length = 0;
  ask(21, [ownerOf('SYM-1')]);
  assert.strictEqual(watchMessages.length, 0);
});

test('a ticket request without a stamp is refused, including the mark of a seen reply', function() {
  save('https://symphony.example.com', token);
  requests.length = 0;
  watchMessages.length = 0;
  ask(19, ['SYM-1', 'c1']);
  ask(5, ['SYM-1', '', '0', '']);
  assert.strictEqual(requests.length, 0);
  assert.deepStrictEqual(watchMessages.map(function(message) {
    return message.Type;
  }), [20, 20]);
});

test('only a list request with the current stamp, or none yet, is answered', function() {
  save('https://symphony.example.com', token);
  const previous = storage['server-generation'];
  save('https://other.example.com', token);
  response = {status: 200, body: '{"tickets": []}'};

  requests.length = 0;
  watchMessages.length = 0;
  ask(1, ['2', '', previous]);
  emit('ready');
  assert.strictEqual(requests.length, 0);
  assert.deepStrictEqual(watchMessages.map(function(message) {
    return message.Type;
  }), [20, 20]);

  [['0', ''], ['0', '', storage['server-generation']]].forEach(function(fields) {
    watchMessages.length = 0;
    ask(1, fields);
    assert.strictEqual(watchMessages[0].Type, 2);
  });
});

// Holds back every request until the test answers it.
function holdRequests(run) {
  const realRequest = global.XMLHttpRequest;
  const held = [];
  global.XMLHttpRequest = function() {
    this.open = function(method) {
      this.method = method;
    };
    this.setRequestHeader = function() {};
    this.send = function() {
      held.push(this);
    };
  };
  try {
    run(held);
  } finally {
    global.XMLHttpRequest = realRequest;
  }
}

test('nothing is posted when the server changes while the ticket is being fetched', function() {
  save('https://symphony.example.com', token);
  const owner = ownerOf('SYM-1');
  holdRequests(function(held) {
    ask(13, [owner, 'key-race', 'reply', 'c1', 'answer']);
    save('https://other.example.com', token);
    held[0].status = 200;
    held[0].responseText = ticketWith([agentReply('c1')]).body;
    held[0].onload();
    assert.deepStrictEqual(held.map(function(request) {
      return request.method;
    }), ['GET']);
  });
});

test('a second send to a ticket waits for the first', function() {
  save('https://symphony.example.com', token);
  response = {status: 200, body: JSON.stringify({
    id: 'SYM-1', description: 'Task', created_at: '2026-11-25T08:00:00+00:00', comments: [],
    allowed_actions: ['reply'],
  })};
  const owner = ownerOf('SYM-1');
  const realRequest = global.XMLHttpRequest;
  const unanswered = [];
  global.XMLHttpRequest = function() {
    this.open = this.setRequestHeader = function() {};
    this.send = function() {
      unanswered.push(this);
    };
  };
  watchMessages.length = 0;
  ask(13, [owner, 'key-3', 'reply', '', 'approved']);
  ask(13, [owner, 'key-4', 'reply', '', 'approved']);
  assert.strictEqual(unanswered.length, 1);
  assert.ok(watchText().includes('key-4\u001fSomething is still being sent'));
  unanswered[0].status = 201;
  unanswered[0].onload();
  ask(13, [owner, 'key-5', 'reply', '', 'approved']);
  assert.strictEqual(unanswered.length, 2);
  global.XMLHttpRequest = realRequest;
});
