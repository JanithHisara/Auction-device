const fs = require('fs');

function stabilize(filePath) {
  let content = fs.readFileSync(filePath, 'utf8');
  const isCrlf = content.includes('\r\n');
  let norm = content.replace(/\r\n/g, '\n');

  // 1. fetchRegisteredCount: remove supabase from deps
  norm = norm.replace(
    '  }, [auction.id, supabase])',
    '  }, [auction.id])'
  );

  // 2. fetchWinners: use initialItems and depend only on auction.id
  norm = norm.replace(
    '      const itemIds = items.map(i => i.id)',
    '      const itemIds = initialItems.map(i => i.id)'
  );
  norm = norm.replace(
    '  }, [items, supabase])',
    '  }, [auction.id])'
  );

  // 3. Main realtime subscription: depend only on [auction.id, user.id]
  norm = norm.replace(
    '  }, [auction.id, initialItems, user.id, supabase, isFixedIncrement, isFreeForm, isIncrementalApproval])',
    '  }, [auction.id, user.id])'
  );

  // 4. Eliminations: remove supabase from deps
  norm = norm.replace(
    '  }, [auction.id, user.id, supabase, isIncrementalApproval])',
    '  }, [auction.id, user.id, isIncrementalApproval])'
  );

  // 5. Holds: remove supabase from deps
  norm = norm.replace(
    '  }, [auction.id, user.id, supabase])',
    '  }, [auction.id, user.id])'
  );

  content = isCrlf ? norm.replace(/\n/g, '\r\n') : norm;
  fs.writeFileSync(filePath, content, 'utf8');
  console.log('Stabilized hooks in:', filePath);
}

stabilize('C:/Janith/New/components/auctions/progressive/ProgressiveRoom.tsx');
stabilize('C:/Janith/New/components/auctions/incremental/IncrementalRoom.tsx');

