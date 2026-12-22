// Numbers shared with src/c/protocol.h.
const messageTypes = {
  refresh: 1,
  tickets: 2,
  notConfigured: 3,
  error: 4,
  readComment: 5,
  comment: 6,
  listHistory: 7,
  history: 8,
  listMenu: 9,
  menu: 10,
  listCanned: 11,
  canned: 12,
  perform: 13,
  performed: 14,
  listCards: 15,
  cards: 16,
  compose: 17,
  review: 18,
  seen: 19,
  serverChanged: 20,
  check: 21,
};

// An AppMessage is limited to the watch's inbox size, so text travels in chunks of UTF-8 bytes.
const chunkSize = 512;
const maximumAttempts = 3;

function encodeUtf8(text) {
  const binary = unescape(encodeURIComponent(text));
  const bytes = [];
  for (let index = 0; index < binary.length; index++) {
    bytes.push(binary.charCodeAt(index));
  }
  return bytes;
}

function decodeUtf8(bytes) {
  let binary = '';
  for (let index = 0; index < bytes.length; index++) {
    binary += String.fromCharCode(bytes[index]);
  }
  return decodeURIComponent(escape(binary));
}

function split(type, transferId, text) {
  const bytes = encodeUtf8(text);
  const messages = [];
  let offset = 0;
  do {
    messages.push({
      Type: type,
      TransferId: transferId,
      Length: bytes.length,
      Offset: offset,
      Data: bytes.slice(offset, offset + chunkSize),
    });
    offset += chunkSize;
  } while (offset < bytes.length);
  return messages;
}

// Sends one AppMessage at a time, because the watch can only take one before acknowledging it.
function createSender(sendMessage) {
  const queue = [];
  let transferId = 0;
  let attempts = 0;

  function sendNext() {
    sendMessage(queue[0].message, function() {
      attempts = 0;
      queue.shift();
      if (queue.length) {
        sendNext();
      }
    }, function() {
      attempts++;
      if (attempts >= maximumAttempts) {
        // The rest of a transfer is useless without this chunk.
        const failed = queue[0].transferId;
        while (queue.length && queue[0].transferId === failed) {
          queue.shift();
        }
        attempts = 0;
        console.log('Could not send a message to the watch.');
      }
      if (queue.length) {
        sendNext();
      }
    });
  }

  return function send(type, text) {
    const idle = queue.length === 0;
    transferId++;
    split(type, transferId, text).forEach(function(message) {
      queue.push({transferId: transferId, message: message});
    });
    if (idle) {
      sendNext();
    }
  };
}

function createReceiver(onText) {
  let bytes = [];
  let transferId = null;

  return function receive(message) {
    if (message.Offset === 0) {
      bytes = [];
      transferId = message.TransferId;
    }
    if (message.TransferId !== transferId || message.Offset !== bytes.length) {
      transferId = null;
      return;
    }
    bytes = bytes.concat(message.Data || []);
    if (bytes.length === message.Length) {
      transferId = null;
      onText(message.Type, decodeUtf8(bytes));
    }
  };
}

module.exports = {
  messageTypes: messageTypes,
  createSender: createSender,
  createReceiver: createReceiver,
};
