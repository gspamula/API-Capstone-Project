# Hokkaido Shinkansen Live Operation Tracker

## Project Overview

This project is a C++ real-time API and data structures project.

The program uses JR Hokkaido's live operation-status API to monitor the Hokkaido Shinkansen line. It checks whether the API is currently reporting delay, cancellation, suspension, or normal operation information.

The program fetches live JSON data, parses it, translates key Japanese status messages into English, converts the timestamp from Japan time to US Eastern time, and stores the data as structured `ShinkansenEvent` objects.

After that, the program analyzes the data using four data structures:

- Priority Queue
- Hash Map
- Graph
- Segment Tree

It also includes benchmark mode to compare these data structures against simpler alternatives.

## API Used

JR Hokkaido live operation-status API:

```text
https://www3.jrhokkaido.co.jp/webunkou/json/senku/senku_24.json
