const Clay = require('@rebble/clay');
const clayConfig = require('./config.json');
const connectionTest = require('./connection_test');
const textarea = require('./textarea');
const messaging = require('./messaging');
const symphony = require('./symphony');
const settings = require('./settings');
const views = require('./views');

// Clay's own event handling would send every setting, the API token included, to the watch.
const clay = new Clay(clayConfig, connectionTest, {
  autoHandleEvents: false,
  userData: {normaliseUrl: symphony.normaliseUrl, parseTickets: symphony.parseTickets},
});
clay.registerComponent(textarea);

const send = messaging.createSender(function(message, success, failure) {
  Pebble.sendAppMessage(message, success, failure);
});

// The Pebble tool logs what an emulator's settings page returns, so the emulator gets no page
// that a token can be typed into. scripts/emulator_settings.py supplies the mock's settings.
const emulatorPage = 'data:text/html;charset=utf-8,' + encodeURIComponent(
  '<p>Emulator settings come from scripts/emulator_settings.py. See AGENTS.md.</p>');

const types = messaging.messageTypes;

const serverChanged = 'The server changed. Go back to the list and open the ticket again.';

// How to answer each request of the watch.
const answers = {};
answers[types.refresh] = function(connection, text, reply) {
  const request = views.parseListRequest(text);
  symphony.fetchTickets(connection, function(error, tickets) {
    reply(error, types.tickets, function() {
      return views.ticketList(tickets, request, connection.stamp);
    });
  });
};
function forTicket(parse, answer) {
  return function(connection, text, reply) {
    const request = parse(text);
    symphony.fetchTicket(connection, request.ticketId, function(error, ticket) {
      answer(error, ticket, request, reply);
    });
  };
}

answers[types.listHistory] = forTicket(
  views.parseOwnedListRequest, function(error, ticket, request, reply) {
    reply(error, types.history, function() {
      return views.historyList(ticket, request);
    });
  });
answers[types.readComment] = forTicket(
  views.parseCommentRequest, function(error, ticket, request, reply) {
    reply(error, types.comment, function() {
      return views.commentView(ticket, request);
    });
  });
answers[types.listMenu] = forTicket(
  views.parseOwnedListRequest, function(error, ticket, request, reply) {
    reply(error, types.menu, function() {
      const hasCannedReplies = settings.cannedReplies().length > 0;
      return views.menuList(ticket, request, request.owner, hasCannedReplies);
    });
  });
answers[types.listCanned] = function(connection, text, reply) {
  const request = views.parseOwnedListRequest(text);
  reply(null, types.canned, function() {
    return views.cannedList(settings.cannedReplies(), request, request.owner);
  });
};

// After a lost response the answers may already be there, so this does not claim they are not.
const newerReply = 'A newer reply has arrived, so nothing was sent this time. ' +
  'Open the ticket and read it before answering again.';

answers[types.listCards] = forTicket(
  function(text) {
    const owner = views.parseOwner(text);
    return {owner: text, ticketId: owner.ticketId};
  }, function(error, ticket, request, reply) {
    const cards = error ? null : views.cardsView(ticket, request.owner);
    reply(error || (cards ? null : 'There are no questions to answer now.'), types.cards,
      function() {
        return cards;
      });
  });
answers[types.compose] = forTicket(
  views.parseComposeRequest, function(error, ticket, request, reply) {
    const review = error ? null : views.reviewView(ticket, request);
    reply(error || (review === null ? newerReply : null), types.review, function() {
      return review;
    });
  });

// The watch sends this once it shows the reply that a ticket opened at. A failure leaves the
// ticket unread, which is the safe way to fail.
function seen(text) {
  const request = views.parseSeen(text);
  const connection = settings.connection();
  if (connection && !connection.error) {
    symphony.markSeen(connection, request.ticketId, request.commentId);
  }
}

// The tickets that something is being sent to, so that nothing is sent to one twice at once.
const sending = {};

// Actions are never repeated on the phone's own initiative, and every one is answered,
// whatever else the watch has asked for since.
function perform(text) {
  const request = views.parsePerformRequest(text);
  const answer = function(error) {
    send(types.performed, views.performResult(request.key, error));
  };
  const connection = settings.connection();
  if (!connection || connection.error) {
    answer('Check the settings in the phone app.');
    return;
  }
  if (sending[request.ticketId]) {
    answer('Something is still being sent to this ticket. Wait a moment.');
    return;
  }
  sending[request.ticketId] = true;
  const finish = function(error) {
    delete sending[request.ticketId];
    answer(error);
  };
  // The settings can change while the ticket is being fetched, so they are read again here.
  const post = function() {
    const latest = settings.connection();
    if (!latest || latest.error || latest.stamp !== request.stamp) {
      finish(serverChanged);
      return;
    }
    symphony.perform(latest, request.ticketId, request.action, request.text, request.key, finish);
  };
  if (!request.replyId) {
    post();
    return;
  }
  // A retry after a lost response has the same key, so the server stores it only once.
  symphony.fetchTicket(connection, request.ticketId, function(error, ticket) {
    if (!error && views.isLatestReply(ticket, request.replyId)) {
      post();
    } else {
      finish(error || newerReply);
    }
  });
}

// Everything the watch sends about a ticket starts with "ticket id|server stamp", and a request
// for the list ends with the stamp of the list on screen, if there is one. A wrong stamp means
// that the watch missed being told of a server change, so it is told again.
function isStale(type, text) {
  const fields = text.split('\u001f');
  const isList = type === types.refresh;
  const stamp = isList ? fields[2] : fields[0].split('|')[1];
  if (stamp === settings.generation() || (isList && !stamp)) {
    return false;
  }
  send(types.serverChanged, '');
  return true;
}

let latestRefresh = 0;
// Refreshes that the watch did not ask for repeat its last request.
const listRequest = {type: types.refresh, text: ''};
let lastRequest = listRequest;

function refresh() {
  latestRefresh++;
  const thisRefresh = latestRefresh;
  const request = lastRequest;
  if (isStale(request.type, request.text)) {
    return;
  }
  const connection = settings.connection();
  if (!connection) {
    send(types.notConfigured, '');
    return;
  }
  if (connection.error) {
    send(types.error, connection.error);
    return;
  }
  answers[request.type](connection, request.text, function(error, type, text) {
    // A slow answer must not overwrite a newer one, or one for older settings.
    if (thisRefresh !== latestRefresh) {
      return;
    }
    if (error) {
      send(types.error, error);
    } else {
      send(type, text());
    }
  });
}

const receive = messaging.createReceiver(function(type, text) {
  // The answers have their own check, in refresh(). A check is answered only when stale.
  if (!answers[type] && isStale(type, text)) {
    return;
  }
  if (type === types.perform) {
    perform(text);
  } else if (type === types.seen) {
    seen(text);
  } else if (answers[type]) {
    lastRequest = {type: type, text: text};
    refresh();
  }
});

Pebble.addEventListener('ready', refresh);

Pebble.addEventListener('appmessage', function(event) {
  receive(event.payload);
});

Pebble.addEventListener('showConfiguration', function() {
  Pebble.openURL(Pebble.platform === 'pypkjs' ? emulatorPage : clay.generateUrl());
});

Pebble.addEventListener('webviewclosed', function(event) {
  if (!event || !event.response) {
    return;
  }
  const before = settings.generation();
  settings.save(event.response);
  if (settings.generation() === before) {
    refresh();
    return;
  }
  // The watch closes everything about the old server's tickets and asks for the list again.
  latestRefresh++;
  lastRequest = listRequest;
  send(types.serverChanged, '');
});
