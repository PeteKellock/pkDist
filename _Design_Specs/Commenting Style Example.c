// ========================================================================================================================================================
// makeBtlZig(): called from RE_init() to make the "Beatle Ziggurat" x->btlZig used by STRAIGHT & OFF sliders in NuClassic scheme.
// x->btlZig is a mapping from btlNum to slider segment. Think of it as segNum[btlNum].
// This is an intermediate step to a full ziggurat. It's a single fixed entity created once at Init time, then used by makeFulZig() at two levels,
//   ...Bar and Beat, to create full ziggurats.
// The reason I do it in two steps is that there are many possible full zigs depending on combinations of Beats/Bar and BtDivn...
//   ... - too many to create and store them all in memory
// Dimensions: btlZig[MAXBTLS+1][MAXVARIANTS][MAXBTLS+1], referenced as btlZig[nBtls][variantNum][btlNum].
// The final cell of each row, in location [MAXBTLS] (aka [LENxBTLZIG - 1]) is the # of segs in the row.
// Note that this is NOT used by the Cross-Rhythm (XR) sliders; they use a Mesh structure instead of a Zig structure and don't need the btlZig.
// ========================================================================================================================================================
void makeBtlZig(t_reA* x)
{
    long nBtls;         // Number of the "block" in btlZig and the SPT, the Z axis. Range: 0 - 16.
    long vrntNum;       // Variant # within each block of btlZig and the SPT, the Y axis, ie referring to single row. Range: 0 - 36.
    long btlNum;        // Beatle #: the position within a single row of btlZig, ie the X axis. Range: 0 - 15.
    long nSPs;          // Number of stress points in a row of the SPT. Range: 0 - 8
    long spIx;          // Index into SPT row (x axis). Range: 0 - 7
    long insertLoc;     // Location (btlNum) in a row of btlZig at which to insert a seg#. Range: 0 - 15
    long insertVal;     // The seg# to insert. Range: 0 to 6
    long nSegsRow;      // Total number of segs in a row of btlZig including Stressed nd Unstressed Points
    
    // STEP 0: First fill all of x->btlZig with -1, the value for unused slots, and set the count of segments in the row (last value in row) = 0
    for (nBtls = 0; nBtls < LENzBTLZIG; nBtls++)            // For 0 to 16
        for (vrntNum = 0; vrntNum < LENyBTLZIG; vrntNum++)  // For 0 to 36
        {
            for (btlNum = 0; btlNum < LENxBTLZIG; btlNum++) // For 0 to 16
                x->btlZig[nBtls][vrntNum][btlNum] = -1;
        }
 
    // STEP 1: Handle special case of nBtls = 1
    x->btlZig[1][0][LENzBTLZIG - 1] = 1;           // The number of segments is 1...
    x->btlZig[1][0][0] = 0;                        // ...and it is slider segment 0

    // STEP 2: MAIN NESTED LOOPS
    for (nBtls = 2; nBtls < LENzBTLZIG; nBtls++)                    // For 2 to 16
    {
        for (vrntNum = 0; vrntNum < NVARIANTS[nBtls]; vrntNum++)       // For 0 to 36
        {
            // STEP 2.1: Handle the Stress Points - ie for all Stress Points (SPs), insert segNums into the btlZig
            if (vrntNum >= LENyBTLZIG) break;       // SAFETY: it should never equal or exceed this value
            nSPs = SPT[nBtls][vrntNum][LENxSPT-1];  // # of Stress Points in current row. Range 0 to 8
            nSPs = CLAMP(nSPs, 0, MAXSPs);          // SAFETY: force index into the safe range
            for (spIx = 0; spIx < nSPs; spIx++)     // For 0 to a value that is never more than 7
            {
                insertLoc = SPT[nBtls][vrntNum][spIx];              // *Where* to insert in btlZig
                insertVal = SPIXTOSEG[nSPs][spIx];                  // *What* to insert in btlZig
                x->btlZig[nBtls][vrntNum][insertLoc] = insertVal;   // Put the val (segNum) in btlZig
            }   // End spIx for loop

            // STEP 2.2: Handle the Unstressed Points: for all Unstressed Points (UPs), insert segNums into the btlZig
            nSPs = SPT[nBtls][vrntNum][LENxSPT - 1];        // nSPs is the last entry in row of the SPT: range here is from 1 to 8
            nSegsRow = NSEGSBYNSPS[nSPs];                   // Range 2 to 5
//            nSegsRow = NSEGSBYNBTLS[nBtls];               // Range 2 to 5. Alternative where nSegs doesn't depend on Variant #. Abandonned 2024-10-08.
            for (btlNum = 0; btlNum < nBtls - 1; btlNum++)  // For 0 to a value that is never more than 14
            {
                if (x->btlZig[nBtls][vrntNum][btlNum] == -1)            // If the entry is blank (ie it's not a Stress Point)...
                    x->btlZig[nBtls][vrntNum][btlNum] = nSegsRow - 1;   // ...set its seg# to a value one above all the SP segs
            }
            x->btlZig[nBtls][vrntNum][nBtls - 1] = nSegsRow - 1;        // The last seg# in a row is always the value one above all the SP segs
 
            // STEP 2.3: Store the total # of segs
            x->btlZig[nBtls][vrntNum][LENxBTLZIG - 1] = CLAMP(nSegsRow, 0, MAXBTLZIGSEGS);     // Store this as last entry in the row
            
        }   // End vrntNum for loop
    }   // End nBtls for loop
}

