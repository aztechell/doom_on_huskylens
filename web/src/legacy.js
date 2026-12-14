const destinations = new Map([["#controls", "controls.html"], ["#restore", "restore.html"]]);
location.replace("./" + (destinations.get(location.hash) || "") + location.search);
